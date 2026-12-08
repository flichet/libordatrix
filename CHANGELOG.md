**Language:** **English** | [Русский](CHANGELOG.ru.md)

# Changelog

All notable changes to **Ordatrix (`libordatrix`)** are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-12-07

### Added
- **Frame Format (`proto_ver = 1`) & Black-Channel Integrity (`include/ordatrix/`, `src/`):**
  - 24-byte Little-Endian frame header (`odx_hdr_t`) with an independent `CRC-8K/3` header check (`hdr_crc8` at byte `23`, Koopman `0xA6`, `HD = 3` up to `247` bits) for `O(1)` corrupted-length rejection and `+1 B` stream resynchronization.
  - Configurable `64 .. 4096 B` frame MTU (`512 B` neutral core default, `1472 / 1460 B` IPv4 defaults in `adapters/socket`), runtime `odx_frame_overhead()`, adaptive `dgram_mtu` / `pipe_mtu` negotiation, and optional 2-byte `dst_node_id` bus addressing (`ODX_FLAG_ADDRESSED = 0x0020`, `0xFFFF` broadcast, `0 B` overhead on point-to-point links).
  - Four negotiated Koopman/Castagnoli trailer CRC profiles (`ODX_CRC32C` default, `ODX_CRC8_FAST`, `ODX_CRC16_K4`, `ODX_CRC32_K6`) with downgrade protection, reboot recovery (`boot_id != 0`), and a generic `io.crc` hardware hook.
- **Zero-Copy `Bip-Buffer` & Deterministic Footprint:**
  - Caller-owned `Bip-Buffer` RX ring (`>= 2 * effective_max_frame`) with two-segment wrap-around CRC verification (`odx_crc_compute_2seg`) and stalled partial-frame expiry (`rx_assembly_timeout_ms`).
  - Zero dynamic allocation (`0 malloc`), zero mutable global state, `0 B` static RAM, and `-Wstack-usage=384 -Werror` enforcement across `-Os`, `-O2`, and `-O3` builds (`odx_session_t`: `920 B` host / `848 B` ARM32; `odx_link_t`: `3 016 B` host / `2 520 B` ARM32).
- **Symmetric Node Catalog, QoS Routing & Bulk Transfers (`odx_link.h`, `odx_units.h`, `odx_xfer.h`):**
  - Live `micro-CBOR` parameter, stream, command, and buffer catalog with canonical 64-bit FNV-1a `catalog_hash` in `HELLO` for `0-RTT` reconnect cache reuse (`SocketLink`, `SerialLink`, `AmpShmLink`).
  - Per-signal `BestEffort` (`KEEP_LAST(1)`) and `Reliable` (`KEEP_ALL`, `ODX_LINK_RELIABLE`) policies aligned with `OMG DDS v1.4`, plus `Send-on-Delta` (`PETC`), minimum interval clamping, adaptive TX throttling, `odx_link_next_wait()`, and 3-byte SI units (`unit_code` + `si_prefix`).
  - Single-frame buffer transfers (`ODX_MSG_BUF_SINGLE = 0x44`) and chunked streaming `BLOB` transfers up to `268 435 451 B` with end-to-end `CRC-32C` (`DEFERRED_CRC`), two-phase `Select-Before-Operate` (`SBO`), and a 16-slot idempotent `request_id` cache.
- **Declarative C11 / C++20 API, `ODX_ENUM` & Compile-Time Configuration (`odx_link_opts.h`, `odx_enum.h`, `odx_user.h`):**
  - Concise C11 helpers (`ODX_LINK_STATIC`, `ODX_START_PIPE`, `ODX_START_DUAL`, `odx_param*`, `odx_stream*`, `odx_cmd`, `odx_buf`, `odx_blob`, `odx_push*`, `odx_set*`, `odx_get`, `odx_call`, `odx_send`, `odx_send_reader`, `odx_poll`, `odx_status_str`) with `ODX_MODE_*` flags alongside explicit option structs.
  - Uniform header-only C++20 interface (`param`, `stream`, `stream_rx`, `cmd`, `buf_bind`, `blob_bind_sink`, `push`, `log`, `poll`, `*_async`, synchronous host `set`/`get<T>`/`get_or<T>`/`call`/`send`/`send_reader`, `odx::Result<T>`, `odx::to_string`) shared across `Link`, `SocketLink`, `SerialLink`, `AmpShmLink`, `Rs422Node`, `Rs485Node`, `NetxDuoNode`, and `Stm32f7*Node`.
  - Zero-RAM `ODX_ENUM(Type, ...)` symbolic dictionaries (`0xFE01..0xFEFF`) for C11 and C++20 enums across all 11 scalar types, read-only and `[min, max]` validation, and `-DODX_USER_FILE=...` build overrides.
- **Optional Embedded Service Modules (`cmake/modules.cmake`, Cortex-M7 `-Os`, `0 B` RAM, `0 B` when unlinked):**
  - `ordatrix::router` (`2 432 B`): multi-port `dst_node_id` frame router without payload copy.
  - `ordatrix::arq` (`4 476 B`): Selective-Repeat `Micro-ARQ` (`W = 1..8`, `AQ` framing, `SACK`).
  - `ordatrix::rs485` (`5 062 B`): half-duplex `RS-485` (`DE`/`TC` control, echo suppression, response batching, early-boot text log capture) and full-duplex `RS-422` (`OX` + `AQ` demultiplexing).
  - `ordatrix::scope` (`1 720 B`): circular RAM oscilloscope with pre-trigger history (`XOSP`, `odx_scope_send` / `Scope::send`).
  - `ordatrix::persist` (`1 622 B`): power-fail-safe dual-slot A/B parameter storage (`OXNV`, `odx_persist_bind` / `Persist::bind`).
  - `ordatrix::ota` (`1 106 B`): headerless streaming firmware/image receiver (accepts MCUboot, raw binary, and FPGA images directly) with pre-erase size gate, `CRC-32C`, optional `verify_image` hook, and `SBO` activation (`odx_ota_bind` / `OtaReceiver::bind`).
- **Platform Adapters, Tooling & Verification (`adapters/*`, `tools/`):**
  - Host and shared-memory adapters: `ordatrix::socket` (`SocketLink`), `ordatrix::serial` (`SerialLink`), `ordatrix::amp_shm` (`1 436 B` Cortex-M7 `-Os`, `0 B` RAM, `AmpShmLink`), and hardware CRC accelerators `ordatrix::crc_stm32` (`954 B` / `4 B` `.bss`) and `ordatrix::crc_arm_acle` (`176 B`).
  - RTOS, network, and MCU HAL adapters: `ordatrix::threadx` (`1 257 B`), `ordatrix::netxduo` (`2 870 B`), and `ordatrix::stm32f7` (`1 604 B`, `0 B` RAM), plus reference platform examples (`stm32h7_eth_zerocopy`, `stm32_rs485_pwm_sync`, `amp_linux_bridge`).
  - Wireshark Lua dissector (`tools/wireshark_odx.lua`), CMake/CPack/`pkg-config` packages, Doxygen API reference, `9` `libFuzzer` targets, `304` CTest suites (`dev`, `release -O3`, `asan-ubsan`, `45` `TSan` suites, `31` `QEMU` ARM/AArch64 cross-tests), **`99.35%` line / `95.39%` branch** LLVM core coverage, and `53 096 B` Cortex-M7 `-Os` core Flash (`0 B` RAM).
