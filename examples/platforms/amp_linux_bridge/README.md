# Linux / Windows AMP Shared-SRAM to Socket Bridge Showcase

Reference heterogeneous multi-core example connecting `Core 0` (real-time MCU core) to `Core 1` (Linux/host gateway):

1. **Real-Time Core (`Core 0`):** Pure C11 `odx_link_t` (`v1.0.0`, `ODX_CHANNEL_UNIFIED`) running over Shared-SRAM (`odx_amp_shm_ep_t`), exposing `pwm_duty` (`SBO`), `phase_current_a` telemetry stream, and `enable_drive` (`SBO` command) via [`amp_linux_bridge_demo.cpp`](amp_linux_bridge_demo.cpp).
2. **Application Bridge (`Core 1`):** Transparent byte bridge forwarding frames between `odx_amp_shm` and an OS stream socket on loopback while preserving end-to-end Ordatrix envelopes (`node_id = 1`, `CRC-32C`, `SBO`).
3. **External Client (`odx::SocketLink`, `enable_udp = false`):** Connects via `connect_and_start()`, updates `pwm_duty` with SBO, triggers `enable_drive`, and receives `phase_current_a` via `client.on_stream<float>("phase_current_a", ...)`.

## Cross-Process POSIX / Linux Deployment (`shm_open`)
For portable CI execution on Linux and Windows, the demo uses `mmap(MAP_SHARED | MAP_ANONYMOUS)` / `CreateFileMappingA`. Between independent Linux processes, replace the allocation with `shm_open("/ordatrix_amp0", O_CREAT | O_RDWR, 0600)` + `ftruncate(fd, 16384)` + `mmap(...)` + `close(fd)`, calling `shm_unlink("/ordatrix_amp0")` on clean shutdown.
