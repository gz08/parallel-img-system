#include "server/benchmark.hpp"
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace server {
bool run_actual_benchmark(const std::string& output_dir, common::JsonValue& report, std::string& error) {
    char self[4096];
    ssize_t length = ::readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (length < 0) { error = "Cannot locate imgbenchmark"; return false; }
    self[length] = '\0';
    std::string program = (std::filesystem::path(self).parent_path() / "imgbenchmark").string();
    std::vector<char*> args{program.data(), const_cast<char*>(output_dir.c_str()), nullptr};
    pid_t child = -1;
    int code = ::posix_spawn(&child, program.c_str(), nullptr, nullptr, args.data(), environ);
    if (code != 0) { error = std::string("Cannot start experiment: ") + std::strerror(code); return false; }
    int status = 0;
    pid_t waited;
    do { waited = ::waitpid(child, &status, 0); } while (waited < 0 && errno == EINTR);
    if (waited != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        error = "Experiment failed; inspect server logs and retry";
        return false;
    }
    std::ifstream input(output_dir + "/report.json");
    try {
        report = common::JsonValue::parse(std::string(std::istreambuf_iterator<char>(input), {}));
        return report.get("results").as_array().size() == 4;
    } catch (const std::exception& ex) {
        error = std::string("Cannot read experiment results: ") + ex.what();
        return false;
    }
}
}
