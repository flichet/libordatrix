**Language:** **English** | [Русский](README.ru.md)

# Ordatrix (`libordatrix`) — Industrial C11 / C++20 Telemetry, RPC & Black-Channel Protocol

> **Deterministic zero-allocation binary telemetry, configuration, and command protocol in C11 and C++20 for bare-metal MCUs, RTOS, and Linux/Windows hosts — over UART, RS-485, UDP/TCP, and Shared-SRAM.**

[![CI](https://github.com/flichet/libordatrix/actions/workflows/ci.yml/badge.svg)](https://github.com/flichet/libordatrix/actions/workflows/ci.yml)
[![Release v1.0.0](https://img.shields.io/badge/release-v1.0.0-blue.svg)](https://github.com/flichet/libordatrix/releases)
[![License Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-green.svg)](https://www.apache.org/licenses/LICENSE-2.0)
[![Standards C11 / C++20](https://img.shields.io/badge/standards-C11%20%7C%20C%2B%2B20-informational.svg)](CMakeLists.txt)
[![Coverage](https://img.shields.io/badge/coverage-99.4%25%20lines%20%7C%2095.4%25%20branches-brightgreen.svg)](.github/workflows/ci.yml)
[![Heap](https://img.shields.io/badge/heap-0%20B%20%2F%20zero--malloc-success.svg)](docs/integration_guide.md)

**Ordatrix** combines low-latency streaming telemetry, live self-describing node catalogs, mathematical frame integrity over noisy links ("Black Channel"), and two-phase `Select-Before-Operate` (`SBO`) command execution across any byte stream or datagram link (`UART`, `RS-422/485`, `Shared SRAM`, `NetX Duo`, OS sockets, or pipes). Both the C11 core (`include/ordatrix/`, `src/`) and the optional embedded modules operate without dynamic memory (`0 malloc`), without mutable global state, and without OS headers.

---

## 1. Architecture & Frame Format

```mermaid
flowchart TB
    APP["Application: C11 firmware or C++20 service"]
    SYM["Node layer: odx_link_t / odx::Link (parameters, streams, commands, logs, buffers, 0-RTT catalog)"]
    CHAN["Channel engines: odx_dgram (64-packet window, fragmentation, TTL) & odx_session (Bip-Buffer, SBO, BLOB)"]
    WIRE["Frame format: 24 B LE header (hdr_crc8) + payload + optional 2 B dst_node_id + 1/2/4 B CRC"]
    HAL["Transport interface (odx_io.h): odx_dgram_io_t, odx_pipe_io_t, optional hardware CRC hook"]
    ADAPT["Optional modules & adapters: Router | ARQ | RS-485 | Scope | Persist | OTA | Socket | Serial | AMP | RTOS/HAL"]

    APP --> SYM --> CHAN --> WIRE --> HAL --> ADAPT
```

```text
+----------------------------------------------------------------------------------+
| Header (24 B, Little-Endian):                                                    |
| magic(2) | proto_ver(1) | msg_type(1) | node_id(2) | schema_or_cmd(2) |          |
| boot_id(4) | seq_or_req_id(4) | tick_ms(4) | flags|payload_len(3) | hdr_crc8(1)  |
+----------------------------------------------------------------------------------+
| Payload (0 .. effective_max_payload B; frame MTU configurable in 64 .. 4096 B)   |
+----------------------------------------------------------------------------------+
| Optional dst_node_id (2 B, Little-Endian, present only on addressed bus frames)  |
+----------------------------------------------------------------------------------+
| Trailer CRC (1, 2, or 4 B): CRC-32C (default), CRC-8-Fast, CRC-16-K4, CRC-32-K6  |
+----------------------------------------------------------------------------------+
```

- **Three operating modes:** dual-channel (`dgram + pipe`: fast unblocked datagram telemetry paired with a reliable command/transfer stream), lightweight `dgram`-only telemetry, or single-stream multiplexed mode (`ODX_CHANNEL_UNIFIED` when `dgram_io == NULL`, multiplexing telemetry and commands over a single `UART` / `RS-485` / `pipe`).
- **Stream resynchronization without copying:** `odx_session_t` parses directly inside the caller's ring buffer (`Bip-Buffer`, `>= 2 * max_frame_size`, `1.5 KiB` total RX+TX RAM at the `512 B` default MTU) using two-segment wrap-around CRC. Byte `23` (`hdr_crc8`, `CRC-8K/3`) rejects corrupted lengths in `O(1)` and advances stream search by `+1 B`.
- **Negotiated CRC profiles:** four Koopman/Castagnoli trailer profiles scale from `1 B` (`CRC-8-Fast` for local shared memory) to full `HD = 6` across `4096 B` frames (`CRC-32-K6`), with automatic downgrade rejection after handshake.
- **Per-signal QoS routing:** aligned with `OMG DDS v1.4`, each stream or event chooses `BestEffort` (`KEEP_LAST(1)`, no head-of-line blocking) or `Reliable` (`KEEP_ALL`, routed automatically over a reliable stream or acknowledged retry command).

---

## 2. Comparison

| Capability | **Ordatrix v1.0.0** | MAVLink v2 | Cyphal (UAVCAN) | Protobuf (`nanopb`) | Modbus RTU/TCP | Raw COBS + CRC |
| --- | :---: | :---: | :---: | :---: | :---: | :---: |
| **Header protection + selectable CRC** | `hdr_crc8` + `HD=2..6` | X.25 CRC-16 + sig | CRC-32C (transfer) | Transport-dependent | CRC-16 (RTU only) | Manual |
| **Per-signal QoS (`BestEffort` / `Reliable`)** | Built-in routing | None | Transfer priority | None | Poll-only | None |
| **Reboot detection (`boot_id != 0`) & replay window** | Built-in (`64` packets) | `8`-bit sequence | `5`-bit transfer ID | None | None | None |
| **Two-phase commands (`Prepare -> Commit` SBO)** | Built-in + `16`-slot cache | External | External | External | Manual | None |
| **Live self-discovery & `0-RTT` catalog cache** | `micro-CBOR` + schema hash | XML codegen | DSDL codegen | `.proto` codegen | Register table | None |
| **`NaN` & `±Inf` rejection** | Mandatory (`isfinite`) | Optional | Optional | None | N/A | Manual |
| **Multiplexed single-stream mode + `+1 B` resync** | `Bip-Buffer` + Unified | Frame resync | CAN/UDP/Serial | External framing | Master-slave poll | Delimiter only |
| **`0 B` heap & `0` OS headers in core** | Strictly enforced | Header-only C | `libcanard` runtime | Static C runtime | Varies | Manual |

### Safety & Resilience Principles
- **Frame & sequence integrity (`IEC 61508` / `IEC 61784-3` Black Channel):** independent header check (`hdr_crc8`) protects `payload_len` before reading trailer offsets; non-zero `boot_id`, 32-bit sequence/request IDs, 64-packet replay windows, relative `ttl_ms`, and `rx_assembly_timeout_ms` guard against corruption, replay, stale data, and stalled partial frames.
- **Input validation (`IEC 62443-4-2 SL 1`):** bounded non-recursive `micro-CBOR` decoding, mandatory `isfinite()` rejection of `NaN`/`±Inf`, read-only and `[min, max]` range checks on parameter writes, and immediate `SBO` disarm on token or timeout mismatch.

> [!IMPORTANT]
> **Standards Disclaimer:** `libordatrix` is designed around the architectural principles of `IEC 61508`, `IEC 61784-3`, and `IEC 62443-4-2 SL 1`, but has **not** undergone independent certification by an accredited body. System-level hazard analysis, qualification, and product certification remain the integrator's responsibility.

---

## 3. Quickstart

```cmake
include(FetchContent)
FetchContent_Declare(ordatrix GIT_REPOSITORY https://github.com/flichet/libordatrix.git GIT_TAG v1.0.0)
FetchContent_MakeAvailable(ordatrix)

target_link_libraries(my_app PRIVATE ordatrix::ordatrix) # C11 core; or ordatrix::cpp, ordatrix::socket_cpp, ...
```

Installed SDK lookup works via `find_package(Ordatrix 1.0 REQUIRED)` or `pkg-config --cflags --libs ordatrix`.

### C11 (Bare-Metal MCU)

```c
#include <stdint.h>
#include "ordatrix/ordatrix.h"

static int32_t uart_send(void *ctx, const uint8_t *data, uint16_t len);
static uint32_t sys_tick_ms(void *ctx);

static odx_status_t on_calibrate(void *ctx, int64_t arg) {
    (void)ctx; (void)arg;
    return ODX_OK;
}

int main(void) {
    const odx_pipe_io_t uart_io = {uart_send, sys_tick_ms, NULL};
    float kp = 1.5F;
    float temp_c = 25.0F;
    uint8_t cal_table[128] = {0};

    ODX_LINK_STATIC(node, 16, 256); /* 16 catalog entries, 256 B max frame */
    if (ODX_START_PIPE(node, 1U, 0x1001U, &uart_io, NULL) != ODX_OK) { return 1; }

    odx_param_range(&node, &kp, "kp", 0.0F, 20.0F, ODX_MODE_SBO);
    odx_stream(&node, &temp_c, "temp_c", 10U, ODX_MODE_FAST);
    odx_cmd(&node, "calibrate", on_calibrate, NULL, ODX_MODE_SBO);
    odx_buf(&node, "cal_table", cal_table, sizeof(cal_table), ODX_MODE_READ_WRITE, NULL, NULL);

    for (;;) {
        odx_push(&node, "temp_c", temp_c);
        odx_poll(&node);
    }
}
```

### C++20 (Host & Embedded)

The same `param`, `stream`, `cmd`, `buf_bind`, `blob_bind_sink`, `push`, and `poll` interface works across `odx::Link`, `odx::SocketLink`, `odx::SerialLink`, `odx::AmpShmLink`, `odx::Rs485Node`, `odx::Rs422Node`, `odx::NetxDuoNode`, and `odx::Stm32f7Rs485Node`:

```cpp
#include <atomic>
#include <cstdio>
#include "ordatrix/odx_socket.hpp"

int main() {
    std::atomic<float> kp{1.5F};
    std::atomic<float> temp_c{25.0F};

    odx::SocketLink node(1U);
    node.param(kp, "kp", 0.0F, 20.0F, odx::Sbo);
    node.stream(temp_c, "temp_c", 10U);
    node.set_unit("temp_c", odx::Unit::Celsius);
    node.cmd("calibrate", [](int64_t) { return odx::Status::Ok; }, odx::Sbo);
    if (!odx::ok(node.listen_and_start("127.0.0.1", 0U))) { return 1; }

    odx::SocketLink host(2U);
    if (!odx::ok(host.connect_and_start("127.0.0.1", node.tcp_port()))) { return 1; }

    host.set("kp", 4.25F); // Runs two-phase SBO Prepare -> Commit automatically
    if (auto res = host.get<float>("kp")) {
        std::printf("kp = %.2f\n", static_cast<double>(res.value));
    }
    host.call("calibrate", 1);

    host.stop();
    node.stop();
    return 0;
}
```

Complete self-verifying examples live in [`examples/mcu_quickstart.c`](examples/mcu_quickstart.c), [`examples/serial_quickstart.cpp`](examples/serial_quickstart.cpp), and [`examples/pc_quickstart.cpp`](examples/pc_quickstart.cpp). Symbolic `ODX_ENUM` dictionaries, streaming `BLOB` transfers, embedded service modules (`ota`, `persist`, `scope`), and compile-time `odx_user.h` configuration are detailed in [docs/integration_guide.md](docs/integration_guide.md).

---

## 4. Transport Contract (`odx_io.h`)

The core talks to any physical link, clock, and optional hardware CRC engine through plain function-pointer tables without pulling OS or vendor headers into application code:

```c
typedef struct {
    int32_t  (*send_dgram)(void *io_ctx, const uint8_t *frame, uint16_t len);
    uint32_t (*get_tick_ms)(void *io_ctx);
    uint32_t (*crc)(odx_crc_profile_t profile, const void *data, size_t len); /* NULL = built-in SW CRC */
} odx_dgram_io_t;

typedef struct {
    int32_t  (*send_bytes)(void *io_ctx, const uint8_t *data, uint16_t len); /* returns 0..len or < 0 */
    uint32_t (*get_tick_ms)(void *io_ctx);
    uint32_t (*crc)(odx_crc_profile_t profile, const void *data, size_t len); /* NULL = built-in SW CRC */
} odx_pipe_io_t;
```

If `send_bytes` accepts only part of a frame (`0 .. len - 1` when a UART DMA ring or socket send buffer is nearly full), `odx_session_t` keeps the unsent tail in `tx_buf` and drains it automatically on subsequent `odx_poll` / `poll()` calls.

---

## 5. Modules, Adapters & Memory Footprint

Static core footprint (`src/odx_*.c` compiled at `-Os` in the Ubuntu 24.04 CI toolchain: `arm-none-eabi-gcc 13.2.1` and `gcc 13.3.0`; `0 B` `.data` and `0 B` `.bss`, `-Wstack-usage=384 -Werror`). Full `sizeof` tables for all context structures are listed in [docs/integration_guide.md](docs/integration_guide.md):

| Core Build Profile | `.text` (B) | `.rodata` (B) | Total Flash (B) | Total RAM (B) |
| --- | ---: | ---: | ---: | ---: |
| **Cortex-M7 (`-Os`, 64 B CRC table)** | **`50 992`** | **`2 104`** | **`53 096`** | **`0`** |
| Cortex-M7 (`-Os`, 1 KiB CRC table) | `51 038` | `3 128` | `54 166` | **`0`** |
| Cortex-M0+ (`-Os`, 64 B CRC table) | `54 562` | `2 104` | `56 666` | **`0`** |
| Host x86-64 (`-Os`, 64 B CRC table) | `78 420` | `2 482` | `80 902` | **`0`** |

| Package | CMake Target | CMake Option | Cortex-M7 `-Os` Flash / RAM | Purpose |
| --- | --- | --- | :---: | --- |
| [adapters/router/](adapters/router/) | `ordatrix::router{_cpp}` | `ODX_BUILD_ROUTER_MODULE` | `2 432 B / 0 B` | Multi-port `dst_node_id` frame router without payload copy |
| [adapters/arq/](adapters/arq/) | `ordatrix::arq{_cpp}` | `ODX_BUILD_ARQ_MODULE` | `4 476 B / 0 B` | Selective-Repeat `Micro-ARQ` (`W = 1..8`, `SACK`) |
| [adapters/rs485/](adapters/rs485/) | `ordatrix::rs485{_cpp}` | `ODX_BUILD_RS485_MODULE` | `5 062 B / 0 B` | Half/full-duplex `RS-485` / `RS-422` (`DE`/`TC`) & boot log capture |
| [adapters/scope/](adapters/scope/) | `ordatrix::scope{_cpp}` | `ODX_BUILD_SCOPE_MODULE` | `1 720 B / 0 B` | Circular RAM oscilloscope with pre-trigger history (`XOSP`) |
| [adapters/persist/](adapters/persist/) | `ordatrix::persist{_cpp}` | `ODX_BUILD_PERSIST_MODULE` | `1 622 B / 0 B` | Power-fail-safe dual-slot A/B parameter storage (`OXNV`) |
| [adapters/ota/](adapters/ota/) | `ordatrix::ota{_cpp}` | `ODX_BUILD_OTA_MODULE` | `1 106 B / 0 B` | Headerless streaming firmware/image receiver with `SBO` commit |
| [adapters/threadx/](adapters/threadx/) | `ordatrix::threadx{_cpp}` | `ODX_BUILD_THREADX_ADAPTER` | `1 257 B / 0 B` | Eclipse ThreadX clock source, `TX_INHERIT` mutex & event runner |
| [adapters/netxduo/](adapters/netxduo/) | `ordatrix::netxduo{_cpp}` | `ODX_BUILD_NETXDUO_ADAPTER` | `2 870 B / 0 B` | NetX Duo dual `UDP` + `TCP` transport (`ZEROCOPY` / `BUFFERED`) |
| [adapters/stm32f7/](adapters/stm32f7/) | `ordatrix::stm32f7{_cpp}` | `ODX_BUILD_STM32F7_ADAPTER` | `1 604 B / 0 B` | STM32F7 HAL UART `DMA`/`IT`, `DE`/`DEM`, D-Cache & MPU helpers |
| [adapters/crc_stm32/](adapters/crc_stm32/) | `ordatrix::crc_stm32{_cpp}` | `ODX_BUILD_CRC_STM32_ADAPTER` | `954 B / 4 B` | Hardware STM32 CRCv2 accelerator (`8`/`16`/`32`-bit polynomials) |
| [adapters/crc_arm_acle/](adapters/crc_arm_acle/) | `ordatrix::crc_arm_acle{_cpp}` | `ODX_BUILD_CRC_ARM_ACLE_ADAPTER` | `176 B / 0 B` | ARMv8 `__crc32c*` hardware CRC instructions |
| [adapters/amp_shm/](adapters/amp_shm/) | `ordatrix::amp_shm{_cpp}` | `ODX_BUILD_AMP_SHM_ADAPTER` | `1 436 B / 0 B` | Lock-free Shared-SRAM SPSC rings + `0-RTT` `AmpShmLink` |
| [adapters/socket/](adapters/socket/) | `ordatrix::socket{_cpp}` | `ODX_BUILD_SOCKET_ADAPTER` | `Host (POSIX / WinSock2)` | Multi-threaded `UDP` + `TCP` host socket runtime (`SocketLink`) |
| [adapters/serial/](adapters/serial/) | `ordatrix::serial{_cpp}` | `ODX_BUILD_SERIAL_ADAPTER` | `Host (TTY / COM / pipe)` | Cross-platform serial port and pipe runtime (`SerialLink`) |

---

## 6. Building, Presets & Repository Layout

| CMake Preset | Purpose | Command |
| --- | --- | --- |
| `dev` | Debug + `-Werror` + `304` CTest checks + clean-room check | `cmake --preset dev && cmake --build --preset dev -j && ctest --preset dev --output-on-failure` |
| `release` | `-O3` optimized build + `304` checks + `bench_core` | `cmake --preset release && cmake --build --preset release -j && ctest --preset release --output-on-failure` |
| `asan-ubsan` | Clang AddressSanitizer + UndefinedBehaviorSanitizer | `cmake --preset asan-ubsan && cmake --build --preset asan-ubsan -j && ctest --preset asan-ubsan` |
| `tsan` | Clang ThreadSanitizer (`45` multi-threaded suites) | `cmake --preset tsan && cmake --build --preset tsan -j && ctest --preset tsan` |
| `coverage` | LLVM source coverage gate (`99.35%` lines / `95.39%` branches) | `cmake --preset coverage && cmake --build --preset coverage -j` |
| `fuzz` | Clang `libFuzzer` suite (`9` protocol & module targets) | `cmake --preset fuzz && cmake --build --preset fuzz -j && ctest --preset fuzz` |

```bash
# Reproducible Docker CI runner (Linux LP64 + ARM Cortex-M7/M0+ + AArch64 QEMU) from Windows, macOS, or Linux:
python3 scripts/ci_local.py          # fast pre-push suite; add --full for the complete 14-stage CI matrix

# Standalone bare-metal ARM Cortex-M7 cross-build and static footprint report:
cmake -S . -B build-m7 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-none-eabi.cmake -DODX_ARM_CPU=cortex-m7 -DCMAKE_BUILD_TYPE=MinSizeRel
python3 scripts/measure_footprint.py --check-zero-ram
```

```text
libordatrix/
├── include/ordatrix/       # Public C11 headers (ordatrix.h) and header-only C++20 facade (ordatrix.hpp)
├── src/                    # Pure C11 core (0 OS headers, 0 malloc, 0 mutable static state)
├── adapters/               # Optional embedded modules (router, arq, rs485, scope, persist, ota) & platform adapters
├── cmake/                  # Modular targets, cross-toolchains (arm-none-eabi, aarch64), packaging, coverage
├── docs/                   # wire_spec.md, integration_guide.md, and road_map.md
├── examples/               # Quickstart programs and platform integrations (STM32H7 Ethernet, STM32 RS-485, AMP bridge)
├── fuzz/ & benchmarks/     # 9 libFuzzer harnesses and bench_core throughput benchmark
├── scripts/                # check_clean_room.py, measure_footprint.py, and Docker CI runner ci_local.py
├── tests/                  # 304 C11 (Unity) and C++20 (GoogleTest) unit, fault-injection, and concurrency suites
└── tools/wireshark_odx.lua # Wireshark Lua dissector for Ordatrix frames and all 4 CRC profiles
```

---

## 7. Documentation, Citation & License

- **Specifications & Guides:** [Wire Protocol Specification (`v1.0.0`)](docs/wire_spec.md) · [Integration & Memory Guide](docs/integration_guide.md) · [Architecture Roadmap](docs/road_map.md) · [Wireshark Dissector](tools/wireshark_odx.lua)
- **Platform Examples:** [STM32H7 Zero-Copy Ethernet](examples/platforms/stm32h7_eth_zerocopy/README.md) · [STM32 RS-485 DMA & PWM Sync](examples/platforms/stm32_rs485_pwm_sync/README.md) · [Shared-SRAM AMP-to-Socket Bridge](examples/platforms/amp_linux_bridge/README.md)
- **Author & Maintainer:** **Andrey Sablin** ([`@flichet`](https://github.com/flichet)) — `flichet@gmail.com` · Citation metadata: [`CITATION.cff`](CITATION.cff)
- **License & Governance:** Apache License 2.0 ([`LICENSE`](LICENSE), [`NOTICE`](NOTICE)) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md) · [Changelog](CHANGELOG.md) · [Code of Conduct](CODE_OF_CONDUCT.md)
