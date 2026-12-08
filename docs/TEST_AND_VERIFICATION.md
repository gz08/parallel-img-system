# 测试与验收材料 (Test & Verification Report)

## 1. 测试环境与可复现参数

- **操作系统**：Linux (`Debian GNU/Linux 13 trixie`, Kernel `6.6.87.2-microsoft-standard-WSL2`, x86_64)
- **编译器**：`g++ (Debian 14.2.0-19) 14.2.0` (`-std=c++17 -O3 -Wall -Wextra -Wpedantic -pthread`)
- **标准启动参数**：
  ```bash
  ./build/imgserver --disk ./data/disk.img --disk-mb 64 --cache-blocks 256 --workers 4 --http-port 8080 --tcp-port 9090 --demo-delay-ms 350
  ```
- **标准性能压测参数**：`--demo-delay-ms 0`，图像尺寸 `1024×768`，`tile_size = 128`（48 个图块），算子 `gaussian_blur` (5×5)。

---

## 2. 串行参考校验（`./build/test_filters`）

测试图像尺寸 `197×143`（非 `64` 整数倍，覆盖边界非规则图块），对比**整图串行参考实现**与**64×64 分块 + Halo 边界采样并行拼接结果**，全部 8 种算子均为 **0 像素误差（字节级完全一致）**：

| 算子名称 | Halo 邻域半径 | 像素对比结果 |
| :--- | :---: | :--- |
| `grayscale` | 0 | 0 pixel diff (PASS) |
| `invert` | 0 | 0 pixel diff (PASS) |
| `gaussian_blur` (5×5) | 2 | 0 pixel diff (PASS) |
| `box_blur` (5×5) | 2 | 0 pixel diff (PASS) |
| `sharpen` (3×3) | 1 | 0 pixel diff (PASS) |
| `sobel_edge` (3×3) | 1 | 0 pixel diff (PASS) |
| `sepia` | 0 | 0 pixel diff (PASS) |
| `brightness_contrast` | 0 | 0 pixel diff (PASS) |

---

## 3. 自研 Inode 文件系统单元测试（`./build/test_osfs`）

- **多级目录与持久化**：验证 `mkdir_p("/jobs/100/tiles")`、非空目录禁止 `rmdir`、`120KB` 文件跨 `indirect1` 一级间接块读写，以及 `unmount()` 后重新 `mount()` 的数据一致性。
- **空间不足（`ENOSPC`）原子回滚**：在 4 MB 镜像中写入 16 KB 有效文件 `/keep.bin`，随后尝试原子写入 8 MB 超容文件。测试确认写入返回失败、`/keep.bin` 原数据保持 100% 完整，且**空闲数据块与空闲 Inode 零泄漏**。
- **整盘备份与恢复**：生成完整磁盘备份（`CRC32=860140941`），删除原文件后执行 `restore_from()`，文件与数据校验和完全恢复。

---

## 4. 真实工作进程故障恢复事件记录（实测抓取）

测试场景：普通用户 `alice` 提交 `Job #1` (`gaussian_blur`, `normal`, 24 tiles)，随后管理员提交 `Job #2` (`sobel_edge`, `high`, 24 tiles)。在 `Job #2` 运行期间向正在处理 `Tile #4` 的工作进程 `PID 7` 发送 `SIGKILL`：

| 序号 (`seq`) | 时间戳 (`ms`) | 事件类型 | Job / Tile / Attempt | Worker PID | 事件详情 |
| :---: | :---: | :--- | :---: | :---: | :--- |
| #21 | `1795764690304` | `TILE_DISPATCHED` | J2 / T4 / A9 | `7` | Dispatched Job #2 Tile #4 (attempt 9) to PID 7 |
| #27 | `1795764690343` | `ADMIN_KILL_WORKER` | J2 / T4 / A9 | `7` | Admin sent SIGKILL to worker PID 7 |
| #28 | `1795764690344` | `WORKER_EXITED` | J2 / T4 / A9 | `7` | Worker PID 7 terminated (`SIGNAL_Killed`) while processing Job #2 Tile #4 |
| #29 | `1795764690344` | `TILE_REQUEUED` | J2 / T4 / A9 | `7` | Re-queued affected Tile #4 of Job #2 at **high** priority (`retry #1`) |
| #31 | `1795764690344` | `TILE_DISPATCHED` | J2 / T4 / A13 | `21` | Dispatched Job #2 Tile #4 (attempt 13) to replacement PID 21 |
| #38 | `1795764690895` | `TILE_COMMITTED` | J2 / T4 / A13 | `21` | PID 21 committed Job #2 Tile #4 (8/24), duration 551 ms |

- 故障检测与重入队总延迟仅 **1 ms**（`1795764690343` -> `1795764690344`）。
- Attempt #9 状态记为 `FAILED_WORKER_EXIT`，Attempt #13 状态记为 `SUCCEEDED`，最终完成计数为 `24/24`（仅计入一次）。

---

## 5. 端到端集成测试（`python3 ./scripts/e2e_verify.py`）

1. **多用户鉴权与 RBAC**：验证 `alice`（普通）、`bob`（普通）、`admin`（管理员）登录，普通用户访问 `/api/admin/overview` 返回 `403 Forbidden`。
2. **双路故障注入**：同一批作业期间，分别通过管理员接口与宿主机 `os.kill(pid, SIGKILL)` 终止两个忙碌工作进程，验证均自动恢复且全作业 `COMPLETED`。
3. **双客户端并发 C++ CLI**：同时启动两个 `imgclient` 进程分别以 `alice` 和 `bob` 登录、提交作业并成功下载结果 PNG。
4. **服务端崩溃续跑**：在作业未完成时对 `imgserver` 发送 `SIGKILL` 强制杀死，重启后自动扫描 OSFS `/jobs/`，保留已提交图块并仅重算缺失图块，最终成功生成完整 `result.png`。

---

## 6. 拓展实验实测数据

### 6.1 LRU 块缓存容量与命中率（同访存序列 `N = 5475`）

| 缓存容量 (4KB 块) | Hits | Misses | Evictions | 命中率 |
| :---: | :---: | :---: | :---: | :---: |
| 4 | 3377 | 2098 | 2094 | **61.68%** |
| 8 | 4205 | 1270 | 1262 | **76.80%** |
| 16 | 4901 | 574 | 558 | **89.52%** |
| 32 | 4944 | 531 | 499 | **90.30%** |
| 64 | 4945 | 530 | 466 | **90.32%** |
| 128 | 5113 | 362 | 234 | **93.39%** |
| 256 | 5269 | 206 | 0 | **96.24%** |
| 512 | 5269 | 206 | 0 | **96.24%** |

### 6.2 调度策略对比（4 工作进程，42 图块混合负载）

| 调度策略 | 高优平均等待 (ms) | 普通平均等待 (ms) | 高优平均周转 (ms) | 普通平均周转 (ms) | Makespan (ms) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| `priority_fifo` | **30.7** | 129.6 | **70.0** | 232.5 | 275 |
| `fcfs` | 148.6 | **70.7** | 195.0 | **132.5** | 275 |
| `sjf` | 52.1 | 118.9 | 95.0 | 207.5 | 275 |
| `aging_priority` | 95.0 | 97.5 | 132.5 | 182.5 | 275 |

### 6.3 多进程加速比测试（`1024×768` 高斯模糊，`demo_delay_ms=0`）

| 工作进程数 | 端到端耗时 (ms) | 服务端作业耗时 (ms) | 说明 |
| :---: | :---: | :---: | :--- |
| 1 Worker | 106.3 | 78 | 串行处理 48 个图块 |
| 2 Workers | 87.7 | 62 | 2 进程并行 |
| 4 Workers | 78.2 | 56 | 4 进程并行（受限于最终串行 PNG 编码阶段，符合 Amdahl 定律） |
| 8 Workers | 79.5 | 56 | IPC 与串行拼接占比主导 |
