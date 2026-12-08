# Ordatrix Architecture Roadmap (`libordatrix`)

> **Core Concept:** A deterministic `0-malloc` C11 protocol core (`odx_link_t`) with a header-only C++20 facade (`namespace odx`) combining **live self-describing node catalogs (`0-RTT` cached via `catalog_hash`)**, **two-tier frame integrity (`HD = 2 .. 6` preserving Zero-Copy DMA)**, **low-age telemetry delivery**, and **two-phase `Select-Before-Operate` (`SBO`) command safety** — scaling from small microcontrollers with `1.5 KiB` of buffer RAM to multi-threaded Linux/Windows servers.

---

## 1. Engineering Niche & Differentiation

| Existing Stack / Standard | Key Strength | Practical Limitation in Target Workloads | What `Ordatrix` Provides Instead |
| :--- | :--- | :--- | :--- |
| **`ASAM XCP` / `Modbus` / `CANopen`** | Compact footprint, `0 malloc` | Offline descriptor files (`.a2l` / `.eds` INI/XML) coupled to firmware builds, strict Master/Slave asymmetry, no built-in two-phase `SBO` | **Live symmetric binary catalog** read directly from the node + `0-RTT` reconnect via `catalog_hash`, compact `uint16_t` runtime IDs, and built-in `SBO` |
| **`Cyphal` (`libcanard` / `libserard`)** | Deterministic, `0-alloc` bus pub/sub | Requires offline `.dsdl` code generation; designed around bus subjects without an integrated parameter/bounds catalog or `SBO` state machine | **Zero code generation** (connect to any node and inspect its parameter catalog, SI units, `[min, max]` bounds, enums, and streams) at comparable C11 size |
| **`Micro-ROS (XRCE-DDS)` / `OPC UA FX`** | Rich high-level ecosystem | `60–150+ KiB` Flash, mandatory `XRCE` proxy agent or heavy runtime, static `.idl`/NodeSet codegen, FIFO queues accumulate stale samples under load | **Direct peer-to-peer communication without a proxy agent** (`53 096 B` / `51.9 KiB` full Cortex-M7 `-Os` archive, smaller with `--gc-sections`, `0 B` RAM) and latest-value caching |
| **`Zenoh-Pico` / raw `CBOR` / `Protobuf`** | Flexible routing & compact encoding | Payload-opaque transport with no physical signal units, parameter range checks, header length-field CRC, or built-in `SBO` | **Built-in operational semantics & Black-Channel integrity** (`param`, `cmd`, `stream`, `log`, `buf/blob`, `NaN`/`±Inf` rejection, and two-tier CRC) |

### Three-Ring Architecture (Zero Unused Overhead)
1. **Ring 1 — Core C11 Library (`ordatrix::ordatrix`, `53 096 B` / `51.9 KiB` Cortex-M7 `-Os` archive, `0 B` static RAM):** frame codec, `Bip-Buffer` stream parser, live catalog, `SBO`, `param/cmd/stream/buf/blob`, and rate/deadband filtering.
2. **Ring 2 — Optional Embedded Modules & Platform Adapters (`adapters/*`, `0 B` when unlinked):**
   - *Delivered in `v1.0.0`:* embedded C11 modules (`router` `2.4 KiB`, `arq` `4.4 KiB`, `rs485` `4.9 KiB`, `scope` `1.7 KiB`, `persist` `1.6 KiB`, `ota` `1.1 KiB`), hardware CRC adapters (`crc_stm32`, `crc_arm_acle`), shared-memory `amp_shm`, RTOS/HAL ports (`threadx`, `netxduo`, `stm32f7`), and host runtimes (`socket`, `serial`).
   - *Planned:* `10BASE-T1S` and `WinUSB` (Stage 2), `timesync` and `auth_ascon` (Stage 3).
3. **Ring 3 — Host SDK & External Tooling (planned Stage 2 `v1.1`):** stable `ordatrix_ffi` C ABI, `Python` and `Rust` bindings, `.mcap` / `Apache Arrow IPC` recording daemon (`odx-bridge`), and `WebAssembly` browser inspector without adding dependencies to MCU builds.

```mermaid
flowchart LR
    S1["Stage 1 (v1.0.0 — Released)<br/>v1 Frame + Bip-Buffer + HEC/CRC + DDS QoS,<br/>Declarative C11/C++20 API, Modules & Adapters"] --> S2["Stage 2 (v1.1 — Planned)<br/>Stable C ABI, Python / Rust, MCAP + Arrow,<br/>WinUSB + WebUSB/WebSerial & 10BASE-T1S"]
    S2 --> S3["Stage 3 (v1.2 — Planned)<br/>Preemptive AoI / LCFS-1, Strided tick_us Batches,<br/>Min-RTT TimeSync, ASCON-MAC & Multi-Link"]
    S3 --> S4["Stage 4 (Backlog)<br/>Specialized Transports: CAN XL,<br/>SPI DMA, BLE GATT, Raw L2"]
```

---

## 2. Mathematical Integrity Model: `HEC` + CRC Profiles (`HD = 2 .. 6`)

### 2.1. Header Length Protection (`hdr_crc8` at Byte `23`)
Per *Koopman, Driscoll & Hall (FAA Technical Report DOT/FAA/TC-14/49, 2015)*, in variable-length frames a single-bit error in an unprotected `payload_len` field shifts the receiver's trailer CRC offset and **reduces effective Hamming distance to `HD = 1 .. 2`**. Byte-stuffing schemes such as `COBS` (*Cheshire & Baker, IEEE/ACM ToN, 1999*) avoid length fields at the cost of scanning and rewriting payload bytes, breaking **Zero-Copy DMA**.

`Ordatrix` keeps a fixed **`24 B`** header and places **`hdr_crc8`** in byte `23` using Koopman polynomial **`0xA6`** (`G(x) = 0x14D`, `CRC-8K/3`, **`HD = 3` up to `247` dataword bits** > `184` bits of header bytes `0..22`), paired with `rx_assembly_timeout_ms` to clear stalled partial frames:
- **On packetized links (`dgram`, `UDP`, `10BASE-T1S`, `CAN XL`, `USB Bulk`):** the transport delivers exact `frame_len`; verifying `frame_len == 24 + addr_sz + payload_len + crc_sz` rejects length mismatches deterministically and preserves the **full algebraic `HD` of the trailer CRC (up to `HD = 6`)**.
- **On unframed byte streams (`pipe` / `UART` / `RS-485`):** `hdr_crc8` rejects all 1- and 2-bit header errors at byte `23` in `O(1)` time, while 3-bit header escapes face independent 32-bit trailer verification (`P_ud(p) ~ 1.09e-7 * p^3 + A_6 * p^6`).
- **Downgrade & reboot safety:** once negotiated, receivers reject lower-rank CRC profiles except for short `HELLO` / `HEARTBEAT` frames (`<= 659 B`) using baseline `ODX_CRC32C` (`HD = 6`) with a new `boot_id`.

### 2.2. Trailer CRC Matrix & `4096 B` Frame Ceiling
The maximum frame size **`ODX_MAX_FRAME_SIZE = 4096 B` (`32 768` bits)** matches the algebraic ceiling of 32-bit `HD = 6` polynomials (`n_max = 32 770` codeword bits for `CRC-32K/6.2`):

| Profile | Polynomial (Koopman / Normal) & Size | Proven `HD` (Full Frame) | Target Workload |
| :--- | :--- | :--- | :--- |
| **`ODX_CRC8_FAST`** | `0xA6` / `0x4D` (`CRC-8K/3`, **1 B**) | **`HD = 2` up to `4096 B`** (`HD = 3` up to `31 B`) | Intra-board `Shared SRAM`, local IPC, links over hardware MAC/USB CRC |
| **`ODX_CRC16_K4`** | `0xD175` / `0xA2EB` (`CRC-16F/4.2`, **2 B**) | **`HD = 4` strictly up to `4095 B`** (MTU clamped `<= 4095 B`) | Cortex-M0+ and 16-bit hardware CRC peripherals |
| **`ODX_CRC32C`** *(Default)* | `0x8F6E37A0` / `0x1EDC6F41` (Castagnoli, **4 B**) | **`HD = 6` up to `659 B`**; **`HD = 4` up to `268 435 451 B`** | Handshake baseline and `BLOB` transfers; hardware `SSE4.2`, `ARMv8 ACLE`, `STM32 CRCv2` |
| **`ODX_CRC32_K6`** | `0x992C1A4C` / `0x32583499` (`CRC-32K/6.2`, **4 B**) | **`HD = 6` across full `4096 B` frame** | Noisy serial/industrial links using `> 659 B` frames |

> **Bulk Transfer Limit (`ODX_MAX_BLOB_SIZE = 268 435 451 B`, `~256 MiB`):** the primitive factor of `CRC-32C` has period `2^31 - 1` bits (`2 147 483 615` dataword bits), preserving end-to-end **`HD = 4`** across the entire transfer.

---

## 3. Release Stages

### Stage 1 (`v1.0.0` — **Released**: `v1` Wire Protocol, Declarative API, Embedded Modules & Platform Adapters)
See [`docs/wire_spec.md`](wire_spec.md) and [`docs/integration_guide.md`](integration_guide.md) for complete wire layouts and API reference:
1. **Core protocol (`include/ordatrix/`, `src/`):** 24-byte `odx_hdr_t` with `hdr_crc8`, 4 negotiated CRC profiles, optional `dst_node_id` bus addressing, zero-copy `Bip-Buffer` (`+1 B` resync, `512 B` core default MTU, `-Wstack-usage=384`), `0-RTT` `catalog_hash`, 3-byte SI units, `SBO`, `BUF_SINGLE`, and streaming `BLOB` transfers.
2. **Declarative C11 / C++20 API & QoS:** per-signal `OMG DDS v1.4` `BestEffort` / `Reliable` routing, symmetric C11 (`odx_param*`, `odx_stream*`, `odx_cmd`, `odx_buf`, `odx_blob`, `odx_send*`) and C++20 (`Link`, `SocketLink`, `SerialLink`, `AmpShmLink`, `Rs422Node`, `Rs485Node`, `NetxDuoNode`, `Stm32f7*Node`) interfaces, zero-RAM `ODX_ENUM` dictionaries, and `odx_user.h` build configuration.
3. **Optional modules & adapters (`adapters/*`):** embedded C11/C++20 modules (`router`, `arq`, `rs485`, `scope`, `persist`, headerless `ota`) and host/RTOS/HAL adapters (`socket`, `serial`, `amp_shm`, `crc_stm32`, `crc_arm_acle`, `threadx`, `netxduo`, `stm32f7`).

---

### Stage 2 (`v1.1` — **Planned**: Host Ecosystem `Python / Rust`, `MCAP + Arrow`, `USB/Wasm` & `10BASE-T1S`)
1. **Stable `ordatrix_ffi` C ABI, `Python` / `Rust` bindings & `odx-bridge`:**
   - ABI-stable shared library, `Python` (`abi3`) wheel, and `no_std` `Rust` crate (`ordatrix-rs`).
   - External `odx-bridge` recorder/gateway writing native **`.mcap`** (`PlotJuggler`, `Foxglove`) and **`Apache Arrow IPC` / `Parquet`** (`ClickHouse`, `DuckDB`, `Polars`).
2. **Driverless `USB` (`CDC-ACM` + `WinUSB WCID`) & Browser `WebAssembly` (`WebUSB` + `WebSerial`):**
   - Microsoft OS 2.0 (`WCID`) `WinUSB` descriptors and a `~35–45 KiB` `WebAssembly` client build talking directly to hardware over `WebUSB` and `WebSerial`.
3. **Industrial Single-Pair Ethernet `10BASE-T1S` (IEEE 802.3cg PLCA):**
   - Multi-drop `10BASE-T1S` adapter over `Open Alliance TC6 SPI` MAC-PHY transceivers.

---

### Stage 3 (`v1.2` — **Planned**: `AoI / LCFS-1` Preemption, Strided `tick_us` Batches, TimeSync & Command MAC)
1. **Preemptive QoS, Age-of-Information (`AoI / LCFS-1`) & `Multi-Link` failover:**
   - Priority preemption of commands, parameters, and `SBO` ahead of bulk `BLOB` chunks; `LCFS-1` single-slot latest-sample replacement (*Kaul, Yates & Gruteser, IEEE INFOCOM 2012*) and redundant-link failover.
2. **Columnar `tick_us` batches & software clock sync (`ordatrix::timesync`):**
   - Strided batch encoding `[t0_us, dt_us, stream_id, N * scalar]` (`ODX_FLAG_TICK_US`, cutting high-rate scalar framing overhead below `10%`) and sliding-window Minimum-RTT clock offset/skew estimation (*Moon, Skelly & Towsley, IEEE INFOCOM 1999*).
3. **Lightweight command authentication (`ordatrix::auth_ascon`) & atomic parameter batches:**
   - Atomic multi-parameter writes (`odx_param_set_batch`, e.g., updating `Kp, Ki, Kd` in one control cycle).
   - Optional command/parameter/`SBO` authentication module (`ODX_FLAG_AUTH`) built on **`ASCON-MAC` (NIST SP 800-232, `~1.2 KiB` Flash, `0 malloc`)**, aligned with `IEC 62443-4-2 SL 2` command-integrity requirements.

---

### Stage 4 (`Backlog` — Specialized Transports)
- **`CAN XL` (ISO 11898-2:2024, up to `2048 B` payload):** native unfragmented Ordatrix frames with hardware bus arbitration.
- **`SPI DMA + DATA_RDY`:** synchronous high-rate chip-to-chip link (`Linux SBC <-> MCU / FPGA`).
- **`BLE GATT`:** wireless maintenance link with adaptive rate throttling.
- **`Raw L2 Ethernet` (`EtherType 0x88B5`):** IP-less Layer-2 commissioning and direct point-to-point link exchange.
