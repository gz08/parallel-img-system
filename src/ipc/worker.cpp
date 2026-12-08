#include "ipc/worker.hpp"
#include "ipc/protocol.hpp"
#include "img/image.hpp"
#include "common/crc32.hpp"
#include <cstring>
#include <unistd.h>
#include <signal.h>
#include <sys/prctl.h>
#include <vector>

namespace ipc {

int run_worker_process(int ipc_fd) {
    // Ensure worker terminates automatically if parent server dies unexpectedly
    ::prctl(PR_SET_PDEATHSIG, SIGTERM);

    while (true) {
        MsgType type{};
        std::vector<uint8_t> payload;
        if (!recv_msg(ipc_fd, type, payload)) {
            break;
        }
        if (type == MsgType::SHUTDOWN) {
            break;
        }
        if (type != MsgType::ASSIGN_TILE) {
            continue;
        }
        if (payload.size() < sizeof(TileAssignHeader)) {
            continue;
        }

        TileAssignHeader req{};
        std::memcpy(&req, payload.data(), sizeof(req));
        size_t expected_in = static_cast<size_t>(req.rw) * req.rh * 3;
        if (payload.size() != sizeof(req) + expected_in) {
            continue;
        }

        int64_t t0 = common::now_ms();
        size_t out_bytes = static_cast<size_t>(req.tile_w) * req.tile_h * 3;
        std::vector<uint8_t> resp_buf(sizeof(TileResultHeader) + out_bytes);

        img::apply_filter_tile(
            static_cast<img::ImageOp>(req.op),
            req.full_w, req.full_h,
            req.tile_x, req.tile_y, req.tile_w, req.tile_h,
            req.rx0, req.ry0, req.rw, req.rh,
            payload.data() + sizeof(req),
            resp_buf.data() + sizeof(TileResultHeader));

        // Optional demo delay for classroom observation of parallel progress & fault injection
        if (req.demo_delay_ms > 0) {
            ::usleep(req.demo_delay_ms * 1000u);
        }

        int64_t elapsed = common::now_ms() - t0;
        TileResultHeader res{};
        res.job_id = req.job_id;
        res.tile_id = req.tile_id;
        res.attempt_id = req.attempt_id;
        res.worker_pid = static_cast<int32_t>(::getpid());
        res.status = 0;
        res.elapsed_ms = elapsed;
        res.tile_w = req.tile_w;
        res.tile_h = req.tile_h;
        std::memcpy(resp_buf.data(), &res, sizeof(res));

        if (!send_msg(ipc_fd, MsgType::TILE_RESULT, resp_buf.data(), static_cast<uint32_t>(resp_buf.size()))) {
            break;
        }
    }

    ::close(ipc_fd);
    return 0;
}

} // namespace ipc
