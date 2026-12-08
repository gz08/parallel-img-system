#pragma once

namespace ipc {

// Main loop executed inside each forked child worker process.
int run_worker_process(int ipc_fd);

} // namespace ipc
