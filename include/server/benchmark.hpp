#pragma once
#include "common/json.hpp"
#include <string>

namespace server {
// Runs the real scheduler in a separate process so the interactive pool is unaffected.
bool run_actual_benchmark(const std::string& output_dir, common::JsonValue& report, std::string& error);
}
