# Ordatrix Integration Guide (`v1.0.0`)

## 1. Architecture and Memory Model

`libordatrix` is written in pure C11 (`-std=c11`) with a header-only C++20 facade (`include/ordatrix/ordatrix.hpp`, `namespace odx`). Both the core (`include/ordatrix/`, `src/`) and the optional embedded modules operate without dynamic allocation (`0 malloc`), without mutable global state, and without OS or HAL headers.

All context structs and channel buffers (`>= 2 * effective_max_frame` RX ring and `>= effective_max_frame` TX buffer, configurable in `64 .. 4096 B`) are owned by the caller. Every embedded C11 target compiles under GCC `-Wstack-usage=384 -Werror` across `-Os`, `-O2`, and `-O3`.

> **Toolchain Note:** Static Flash/RAM and `sizeof` tables below match `python3 scripts/measure_footprint.py --check-zero-ram` in the Ubuntu 24.04 CI container (`GCC 13.3.0 LP64`, `arm-none-eabi-gcc 13.2.1`, mock RTOS SDK headers for `threadx` / `netxduo`). Exact `sizeof(odx_threadx_runner_t)` and `sizeof(odx_netxduo_t)` follow vendor SDK `ULONG` and control-block definitions (`112 B` / `408 B` on 64-bit Windows `LLP64` mocks).

### Core Static Flash & RAM (`src/odx_*.c`, `-Os`)
| Target Profile | `.text` (B) | `.rodata` (B) | `.data` (B) | `.bss` (B) | Total Flash (B) | Total RAM (B) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Host x86-64 (`-Os`, 1 KiB CRC table) | `78 477` | `3 506` | `0` | `0` | `81 983` | **`0`** |
| Host x86-64 (`-Os`, `ODX_CRC32C_SMALL_TABLE=1`) | `78 420` | `2 482` | `0` | `0` | `80 902` | **`0`** |
| Cortex-M7 (`-Os`, 1 KiB CRC table) | `51 038` | `3 128` | `0` | `0` | `54 166` | **`0`** |
| **Cortex-M7 (`-Os`, 64 B CRC table)** | **`50 992`** | **`2 104`** | **`0`** | **`0`** | **`53 096`** | **`0`** |
| Cortex-M0+ (`-Os`, 1 KiB CRC table) | `54 604` | `3 128` | `0` | `0` | `57 732` | **`0`** |
| Cortex-M0+ (`-Os`, 64 B CRC table) | `54 562` | `2 104` | `0` | `0` | `56 666` | **`0`** |

### Optional Embedded C11 Modules (`cmake/modules.cmake`, Cortex-M7 `-Os`, `0 B` When Unlinked)
| Module Target (`C11` / `C++20`) | `.text` (B) | `.rodata` (B) | `.data` (B) | `.bss` (B) | Total Flash (B) | Total RAM (B) | Role |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| `ordatrix::router` / `_cpp` | `2 432` | `0` | `0` | `0` | `2 432` | **`0`** | Multi-port `dst_node_id` router without payload copy |
| `ordatrix::arq` / `_cpp` | `4 436` | `40` | `0` | `0` | `4 476` | **`0`** | Selective-Repeat `Micro-ARQ` (`W = 1..8`, `SACK`) |
| `ordatrix::rs485` / `_cpp` | `5 038` | `24` | `0` | `0` | `5 062` | **`0`** | Multi-drop RS-485 `DE`/`TC` & boot log capture |
| `ordatrix::scope` / `_cpp` | `1 720` | `0` | `0` | `0` | `1 720` | **`0`** | Pre-trigger circular RAM oscilloscope (`XOSP`) |
| `ordatrix::persist` / `_cpp` | `1 622` | `0` | `0` | `0` | `1 622` | **`0`** | Power-safe dual-slot A/B NV parameter store (`OXNV`) |
| `ordatrix::ota` / `_cpp` | `1 094` | `12` | `0` | `0` | `1 106` | **`0`** | Headerless streaming OTA receiver with `SBO` commit |

### RTOS, Network, MCU HAL, Hardware CRC & Shared-Memory Adapters (Cortex-M7 `-Os`)
| Adapter Target (`C11` / `C++20`) | `.text` (B) | `.rodata` (B) | `.data` (B) | `.bss` (B) | Total Flash (B) | Total RAM (B) | Role |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| `ordatrix::threadx` / `_cpp` | `1 238` | `19` | `0` | `0` | `1 257` | **`0`** | ThreadX clock source, `TX_INHERIT` mutex & event runner |
| `ordatrix::netxduo` / `_cpp` | `2 854` | `16` | `0` | `0` | `2 870` | **`0`** | NetX Duo dual UDP/TCP (`ZEROCOPY` + `BUFFERED`) |
| `ordatrix::stm32f7` / `_cpp` | `1 604` | `0` | `0` | `0` | `1 604` | **`0`** | STM32F7 HAL UART `DMA`/`IT`, `DE`/`DEM`, D-Cache & MPU |
| `ordatrix::crc_stm32` / `_cpp` | `954` | `0` | `0` | `4` | `954` | `4` | STM32 CRCv2 (`4 B` `.bss` default-hook instance pointer) |
| `ordatrix::crc_arm_acle` / `_cpp` | `176` | `0` | `0` | `0` | `176` | **`0`** | ARMv8 ACLE `CRC-32C` (`__crc32c*` + software fallback) |
| `ordatrix::amp_shm` / `_cpp` | `1 424` | `12` | `0` | `0` | `1 436` | **`0`** | Lock-free Shared-SRAM SPSC rings |

### `sizeof` Context Footprint (CI `LP64` Host / Cortex-M7)
| Struct | 64-bit Host (B) | Cortex-M7 (B) | Caller Buffer Notes |
| --- | ---: | ---: | --- |
| `odx_hdr_t` | `24` | `24` | Aligned unpacked C11 header (`odx_frame.h` Little-Endian codec) |
| `odx_dgram_tx_t` | `104` | `88` | Plus caller frame buffer (`64 .. 4096 B`) |
| `odx_dgram_rx_t` | `240` | `216` | Plus optional reassembly buffer (`<= 64` fragments) |
| `odx_session_t` | `920` | `848` | Zero-copy `Bip-Buffer`; `rx_buf >= 2 * max_frame`, `tx_buf >= max_frame` |
| `odx_link_t` | `3 016` | `2 520` | Plus caller `entries[]` and `rx_cache[]` (`16 B` per cached stream) |
| `odx_link_entry_t` | `248` | `200` | Catalog metadata, bounds, rate/delta filters, 3-byte SI units, atomic hook |
| `odx_link_val_t` | `16` | `16` | Tagged scalar union (`bool`, `i32`, `i64`, `u32`, `u64`, `f32`, `f64`) |
| `odx_schema_desc_t` | `16` | `12` | Struct telemetry record layout header |
| `odx_blob_tx_t` | `40` | `28` | Non-blocking `BLOB` sender state (up to `268 435 451 B`) |
| `odx_router_t` | `544` | `496` | Plus caller `ports[P]`, `routes[R]`, and `P` RX rings |
| `odx_arq_t` | `472` | `404` | Plus caller TX/RX window slots and raw `Bip-Buffer` |
| `odx_rs485_t` | `304` | `208` | Plus `tx_queue_buf`, `rx_raw_buf`, and optional `tap_line_buf` |
| `odx_scope_t` | `232` | `192` | Plus caller `sample_depth * row_stride` sample ring |
| `odx_persist_t` | `56` | `32` | Plus caller snapshot scratch buffer (`>= slot_cap`, min `64 B`) |
| `odx_ota_t` | `136` | `96` | Headerless streaming OTA state (`verify_image` + `SBO` commit) |
| `odx_threadx_runner_t` | `128` | `68` | Event-driven `TX_THREAD` + `TX_EVENT_FLAGS_GROUP` runner |
| `odx_netxduo_t` | `432` | `260` | Dual `NX_UDP_SOCKET` + `NX_TCP_SOCKET` transport state |
| `odx_stm32f7_uart_t` | `200` | `120` | STM32F7 HAL UART `DMA`/`IT` driver state |

---

## 2. Node Layer (`odx_link_t` & `odx::Link`)

Most applications work through `odx_link_t` / `odx::Link` in **dual-channel (`dgram + pipe`)**, **`dgram`-only**, or **single-stream multiplexed mode (`ODX_CHANNEL_UNIFIED`)**.

### Framing, Multi-Drop & QoS
- **Default MTU (`512 B`):** `odx_link_cfg_init(&cfg, node_id, boot_id)` selects `ODX_DEFAULT_FRAME_SIZE = 512 B` (`1024 B` RX + `512 B` TX = `1.5 KiB` session RAM, matching `SerialLink` and `AmpShmLink`). `adapters/socket` defaults to IPv4 `1472 B` (UDP) and `1460 B` (TCP). Set `max_frame_size` anywhere in `64 .. 4096 B`; `odx_frame_overhead()` computes exact header + `dst_node_id` + CRC overhead.
- **Single-stream & multi-drop buses:** setting `cfg.pipe_io != NULL` with `cfg.dgram_io == NULL` activates `ODX_CHANNEL_UNIFIED`. Multi-drop links select target peers via `odx_link_set_dst_node_id()` / `odx_link_select_peer()`.
- **Per-signal QoS (`OMG DDS v1.4`):**
  - `BestEffort` (`odx::Fast` / `ODX_MODE_FAST`, default): `KEEP_LAST(1)` latest-value caching (`rx_cache`), `dgram_ttl_ms` freshness limit, and rate/deadband filtering (`period_ms`, `min_period_ms`, `deadband_delta`) sent without head-of-line blocking.
  - `Reliable` (`odx::Reliable` / `ODX_MODE_RELIABLE`): ordered `KEEP_ALL` delivery routed over a reliable stream when available (TCP or `Micro-ARQ`), or automatically retried via acknowledged session command `0xFF03` (`16`-slot deduplication cache) on half-duplex buses.

### Declarative Application API
- **C++20 (`namespace odx`):** uniform across `Link`, `SocketLink`, `SerialLink`, `AmpShmLink`, `Rs422Node`, `Rs485Node`, `NetxDuoNode`, `Stm32f7Rs485Node`, and `Stm32f7Rs422Node` using `ModeFlags` (`Fast`, `Reliable`, `ReadWrite`, `ReadOnly`, `Sbo` / `DoubleConfirm`, `WritableRate`, `Critical`) across all 11 scalar types (`bool`, `int8_t`..`uint64_t`, `float`, `double`) and `ODX_ENUM`:
  - **Registration:** `param(var, name, flags)`, `param(var, name, min, max, flags)`, `stream(var, name, period_ms, flags)`, `stream(var, name, flags)`, `stream_rx(var, name)`, `cmd(name, fn, flags)`, `buf_bind(name, span, flags, on_ready, ctx)`, `blob_bind_sink(name, on_chunk, on_commit, on_abort, ctx, flags)`, `set_unit(name, unit, prefix)`.
  - **Non-blocking node calls:** `push(name, val)`, `log(msg)`, `poll()`, `set_async`, `get_async<T>`, `call_async`, `send_async`, `send_reader_async`.
  - **Synchronous host calls (`SocketLink` / `SerialLink`):** `set(name, val)`, `get<T>(name)` (`Result<T>`), `get(name, out&)`, `get_or<T>(name, fallback)`, `call(name, arg)`, `send(name, span)`, `send_reader(name, total_len, reader, ctx)`, `to_string(Status)`.
- **C11 (`include/ordatrix/odx_link_opts.h`):**
  - **Setup & registration (`ODX_MODE_*`):** `ODX_LINK_STATIC(name, max_entries, frame_max)`, `ODX_START_PIPE`, `ODX_START_DUAL`, `odx_param`, `odx_param_range`, `odx_param_enum`, `odx_stream`, `odx_stream_enum`, `odx_stream_rx`, `odx_stream_rx_enum`, `odx_cmd`, `odx_buf`, `odx_blob`, `odx_set_unit_name`.
  - **Runtime operations:** `_Generic` 11-scalar `odx_push` and `odx_set`, `odx_push_enum`, `odx_set_enum`, `odx_get`, `odx_call`, `odx_send`, `odx_send_reader` (sends a single `BUF_SINGLE` frame when payload fits MTU, or chunks a `BLOB` up to `268 435 451 B` automatically), `odx_poll`, `odx_status_str` (optional `ODX_DISABLE_STATUS_STRINGS`).
  - **Option structs:** `odx_param_opts_t` / `odx_link_param_add` and `odx::ParamOpts<T>` / `StreamOpts` / `CmdOpts` remain available when explicit numeric IDs or custom intervals are required.

### Symbolic Enumerations (`ODX_ENUM`, `include/ordatrix/odx_enum.h`)
- Declares `.rodata` enum dictionaries (`0 B` RAM) for C11 `enum`, C++ `enum`, and C++20 `enum class`:
  ```cpp
  enum class DriveMode : uint8_t { IDLE = 0, MANUAL = 1, REGULATOR = 2 };
  ODX_ENUM(DriveMode, IDLE, MANUAL, REGULATOR);
  ```
- Deduplicates one schema dictionary (`0xFE01..0xFEFF`) across all parameters and streams sharing the enum type, includes it in `catalog_hash` for `0-RTT` caching, validates incoming numeric writes against declared constants (`ODX_ERR_OUT_OF_RANGE`), preserves narrow `1`/`2`/`4`/`8`-byte variable widths safely, and enables symbolic host writes (`host.set("mode_req", "REGULATOR")`).

### Compile-Time Configuration (`include/ordatrix/odx_user.h`)
Pass `-DODX_USER_FILE="path/to/my_user.h"` in CMake (or define `ODX_INCLUDE_USER_DEFINE_FILE` before including `ordatrix.h`) to override default limits without editing library headers:

| Macro | Default | Purpose |
| --- | ---: | --- |
| `ODX_DEFAULT_FRAME_SIZE` | `512U` | Default core/serial/AMP max frame size (`64 .. 4096 B`) |
| `ODX_CRC32C_SMALL_TABLE` | `0` | Use `64 B` nibble table instead of `1 KiB` CRC-32C lookup table |
| `ODX_LINK_NAME_MAX` | `32U` | Local node entry name buffer (`8 .. 256 B`, supports UTF-8) |
| `ODX_LINK_REMOTE_NAME_MAX` | `128U` | Remote catalog discovery decode buffer on host/client |
| `ODX_ENUM_NAME_MAX` / `ODX_ENUM_MAX_ITEMS` | `32U` / `32U` | Max enum label length and max constants per `ODX_ENUM` |
| `ODX_LINK_LOG_MAX_TEXT` | `240U` | Maximum UTF-8 diagnostic log message length (bytes) |
| `ODX_SESSION_IDEMPOTENT_SLOTS` | `16U` | Server `request_id` replay deduplication cache depth |
| `ODX_LINK_MAX_PENDING_SINGLE` / `_EVENTS` | `4U` / `4U` | Concurrent single-frame buffer TX and reliable event slots |
| `ODX_SBO_DEFAULT_TTL_MS` | `2000U` | Default `Prepare -> Commit` armed window timeout (ms) |
| `ODX_RX_ASSEMBLY_DEFAULT_MS` | `500U` | Stalled partial-frame recovery timeout on byte streams (ms) |

### Thread-Safe Host Adapters (`odx::SocketLink` & `odx::SerialLink`)
Mutex-guarded background workers (`adapters/host_common/`) support `std::atomic<T>&` bindings, link-owned parameter storage (`param_val`, `stream_reg`), `with_lock()`, and `0-RTT` catalog + enum dictionary caching (`catalog_cache_hits()`, `clear_catalog_cache()`).

Reserved IDs: `1..0x7FFF` application entries; `0x8000..0xFDFF` paginated `BROWSE`; `0xFE01..0xFEFF` enum dictionaries; `0xFF00` `HELLO`, `0xFF01` parameter write, `0xFF02` stream rate/loss, `0xFF03` reliable event push, `0xFF10` scalar stream batch, `0xFF11` UTF-8 log.

---

## 3. Transport Interface (`odx_io.h`), `boot_id` & Stream Loop

Implement only the callbacks your transport needs (`odx_dgram_io_t`, `odx_pipe_io_t`, or `odx_transport_t`):

```c
static int32_t my_send_dgram(void *io_ctx, const uint8_t *frame, uint16_t len);
static int32_t my_send_bytes(void *io_ctx, const uint8_t *data, uint16_t len);
static uint32_t my_get_tick_ms(void *io_ctx);
static uint32_t my_hw_crc(odx_crc_profile_t profile, const void *data, size_t len); /* optional */

static const odx_dgram_io_t k_dgram_io = {my_send_dgram, my_get_tick_ms, my_hw_crc};
static const odx_pipe_io_t  k_pipe_io  = {my_send_bytes, my_get_tick_ms, NULL};
```

- **`boot_id != 0` & CRC downgrade guard:** initialize nodes with a non-zero `boot_id` (from a hardware RNG or persistent boot counter). Changing `boot_id` resets peer replay windows, disarms `SBO`/`BLOB` state, and fires `on_peer_reboot`. After handshake (`CRC8_FAST < CRC16_K4 < CRC32C < CRC32_K6`), receivers reject lower CRC profiles except for short `<= 659 B` `ODX_CRC32C` `HEARTBEAT`/`HELLO` frames carrying a new `boot_id`.
- **Feeding bytes & polling:** pass received datagrams to `odx_dgram_feed` and byte-stream chunks to `odx_session_feed` / `odx_link_feed_bytes`, then call `odx_poll(&node)` (or `node.poll()`) to flush partial TX tails and advance timers (`odx_link_next_wait` reports the next timer deadline for RTOS sleep).

---

## 4. Struct Telemetry Schemas & C++20 Reflection

For custom multi-field telemetry structs or typed RPC payloads on `odx_dgram` / `odx_session`, use `ODX_FIELD` + `ODX_SCHEMA_INIT_FOR` in C11 or `ODX_FIELDS` in C++20:

```cpp
#include "ordatrix/ordatrix.hpp"

struct PidCfg {
    float kp;
    float ki;
    bool enabled;
    ODX_FIELDS(PidCfg, odx::field<1>("kp", &PidCfg::kp),
               odx::field<2>("ki", &PidCfg::ki), odx::field<3>("enabled", &PidCfg::enabled))
};

void send_pid_update(odx::DgramTx<PidCfg, 256> &tx, odx::Session<1024, 512> &sess, uint32_t now_ms) {
    const PidCfg cfg{2.5F, 0.4F, true};
    tx.push(now_ms, cfg);
    sess.exec_critical(10U, cfg, [](const odx::CmdResult &) {});
}
```

---

## 5. CRC Options, Embedded Service Modules & Platform Adapters

| Option / Target | Footprint / Hardware | Notes |
| --- | --- | --- |
| Default software CRC | `1 024 B` `.rodata` table | `CRC-32C`, `CRC-8K/3` (`0x4D`), `CRC-16F/4.2` (`0xA2EB`), `CRC-32K/6.2` (`0x32583499`) |
| `-DODX_CRC32C_SMALL_TABLE=1` | `64 B` `.rodata` (`~1.07 KiB` less Flash) | Compact nibble lookup for small-Flash Cortex-M0+/M3/M4 |
| `ordatrix::crc_stm32` | STM32 CRCv2 (`POLYSIZE` `8`/`16`/`32`) | Accelerates all 4 Ordatrix profiles + host RTL test model |
| `ordatrix::crc_arm_acle` | ARMv8 `__crc32cb/h/w/d` | Hardware `ODX_CRC32C` with software fallback for other profiles |

### Optional Embedded Service Modules (`adapters/*`)
- **`ordatrix::router{_cpp}`:** multi-port `dst_node_id` frame router (`odx_router_feed_bytes`, `odx_router_poll`).
- **`ordatrix::arq{_cpp}`:** Selective-Repeat `Micro-ARQ` (`W = 1..8`) layered under `odx_link` via `odx_arq_upper_pipe_io()`.
- **`ordatrix::rs485{_cpp}`:** half/full-duplex transceiver with `TC`-gated `DE` release (`odx_rs485_on_uart_tc`), circular DMA RX ingestion (`odx_rs485_ingest_dma_ring`), response batching, and ANSI-stripped early-boot text log capture (`odx_rs485_tap_flush`).
- **`ordatrix::scope{_cpp}`:** pre-trigger circular RAM oscilloscope (`<= 8` channels, `XOSP` format, `odx_scope_send` / `scope.send`).
- **`ordatrix::persist{_cpp}`:** dual-slot A/B non-volatile parameter store (`OXNV`, `odx_persist_save` / `load` / `bind`).
- **`ordatrix::ota{_cpp}`:** streaming firmware/image receiver accepting MCUboot, raw binary, or FPGA images without a wrapper header. Checks `1 <= size <= max_image_size` before erasing flash, verifies contiguous offsets, end-to-end `CRC-32C`, and optional `hash_*` + `verify_image` hooks, and activates via two-phase `SBO`:

```cpp
#include "ordatrix/odx_ota.hpp"
#include "ordatrix/odx_persist.hpp"
#include "ordatrix/odx_scope.hpp"

void bind_services(odx::Link<16> &link, const odx_persist_io_t &nv_io, void *nv_ctx, const odx_ota_cfg_t &ota_cfg,
                   odx::Persist<1024> &persist, odx::Scope<4, 128> &scope, odx::OtaReceiver &ota) {
    persist.init(nv_io, nv_ctx);
    persist.load(link);
    persist.bind(link, "nv_cfg");

    scope.init();

    ota.init(ota_cfg);
    ota.bind(link, "fw_ota");
    ota.bind_commit(link, "fw_commit");
}
```

### Platform Adapters & Examples
- **`ordatrix::amp_shm{_cpp}`:** lock-free 32/64-bit ABI-safe `192 B` cache-aligned Shared-SRAM SPSC rings and `odx::AmpShmLink` (`CrcProfile::Crc8Fast` default, `0-RTT` `discover_async` cache).
- **`ordatrix::threadx{_cpp}`:** Eclipse ThreadX (`tx_api.h`) `tx_time_get()` clock source, `TX_INHERIT` mutex, and event-driven `TX_THREAD` runner sleeping on `odx_link_next_wait()`.
- **`ordatrix::netxduo{_cpp}`:** NetX Duo (`nx_api.h`) `NX_UDP_SOCKET` + `NX_TCP_SOCKET` adapter supporting `NX_PACKET` zero-copy DMA and buffered modes.
- **`ordatrix::stm32f7{_cpp}`:** STM32F7 HAL (`stm32f7xx_hal.h`) `RS-485 / RS-422` UART driver with `ReceiveToIdle_DMA`, `32 B` D-Cache maintenance, hardware `DEM` or `UART_IT_TC` `DE` release, and MPU helpers.
- **Platform Examples:** [STM32H7 Zero-Copy Ethernet](../examples/platforms/stm32h7_eth_zerocopy/README.md), [STM32 RS-485 DMA & PWM Sync](../examples/platforms/stm32_rs485_pwm_sync/README.md), and [Shared-SRAM AMP-to-Socket Bridge](../examples/platforms/amp_linux_bridge/README.md).

---

## 6. CMake Packaging, `pkg-config` & Cross-Compilation

```cmake
find_package(Ordatrix 1.0.0 EXACT CONFIG REQUIRED COMPONENTS cpp socket_cpp serial_cpp rs485_cpp)
target_link_libraries(my_app PRIVATE ordatrix::cpp ordatrix::socket_cpp ordatrix::serial_cpp ordatrix::rs485_cpp)
```

```bash
cmake -S . -B build-m7 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-none-eabi.cmake -DODX_ARM_CPU=cortex-m7 -DCMAKE_BUILD_TYPE=MinSizeRel
cmake -S . -B build-arm64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake -DCMAKE_BUILD_TYPE=Release
pkg-config --cflags --libs ordatrix ordatrix-rs485 ordatrix-router
```

`cmake --install` exports `ordatrix.pc` plus modular `ordatrix-*.pc` files (`router`, `arq`, `rs485`, `scope`, `persist`, `ota`, `socket`, `serial`, `amp-shm`, `crc-stm32`, `crc-arm-acle`, and `threadx` / `netxduo` / `stm32f7` when vendor SDKs are configured).
