# Ordatrix Binary Wire Protocol Specification (`v1.0.0`)

## 1. Channel Limits, Frame Sizing & Modes

- **Byte Order:** Little-Endian for all Ordatrix frame headers, optional `dst_node_id` fields, CRC trailers, channel/`BLOB` sub-headers, and scalar telemetry fields; Big-Endian (network order) inside definite-length RFC 8949 `micro-CBOR` items.
- **Framing Bounds:**
  - **Envelope Overhead:** `24 + addr_sz + crc_size` bytes (`addr_sz = 2 B` when `ODX_FLAG_ADDRESSED` is set, else `0 B`; total `25..28 B` unaddressed or `27..30 B` addressed), leaving `effective_max_payload = effective_max_frame - 24 - addr_sz - crc_size`.
  - **Minimum Frame Size (`ODX_MIN_FRAME_SIZE`):** `64 B` (`36..39 B` unaddressed or `34..37 B` addressed payload).
  - **Maximum Frame Size (`ODX_MAX_FRAME_SIZE`):** `4096 B` (12-bit `payload_len` wire ceiling `0..4095`):
    - Unaddressed (`0 B` addr): up to `4068 B` (`4 B` CRC), `4069 B` (`4095 B` frame cap under `ODX_CRC16_K4`), or `4071 B` (`1 B` `ODX_CRC8_FAST`); capped at `631 B` under `ODX_CRC32C + STRICT_HD6` (`659 B` frame).
    - Addressed (`2 B` `dst_node_id`): up to `4066 B` (`4 B` CRC), `4067 B` (`ODX_CRC16_K4`), or `4069 B` (`ODX_CRC8_FAST`); capped at `629 B` under `ODX_CRC32C + STRICT_HD6`.
  - **Maximum BLOB Size (`ODX_MAX_BLOB_SIZE`):** `268 435 451 B` (`~256 MiB`, exact Koopman `HD = 4` safe dataword limit for end-to-end `CRC-32C` in `BLOB_START` / `BLOB_FINISH`).
- **Channel Modes (`odx_channel_mode_t`, `[64 .. 4096] B`):**
  - Active frame limit: `effective_max_frame = min(local_mtu, peer_mtu, profile_max_frame(profile, strict_hd6))`.
  - **Datagram (`ODX_CHANNEL_DGRAM = 1`):** packetized framing for low-latency telemetry (`0x01`, `0x02`).
  - **Byte-Stream / Pipe (`ODX_CHANNEL_PIPE = 2`):** stream framing (`+1 B` resync via `hdr_crc8`) for discovery, commands/`SBO`, logs, and bulk transfers (`0x10..0x44`).
  - **Unified Single-Pipe (`ODX_CHANNEL_UNIFIED = 3`):** multiplexes datagram (`0x01..0x02`) and session (`0x10..0x44`) frames over one byte stream bounded by `pipe_mtu`.

---

## 2. Frame Layout (`24 B` Header + `N` Payload + `0/2 B` Addr + `1/2/4 B` CRC)

### 2.1. Wire Header (`24` Bytes, Little-Endian)

| Offset | Size | Field | Type | Wire Rules |
| :--- | :--- | :--- | :--- | :--- |
| `0` | `2` | `magic` | `uint16_t` | Must equal `0x584F` (`'O'`, `'X'` on wire) |
| `2` | `1` | `proto_ver` | `uint8_t` | Must equal `1` (`ODX_PROTO_VERSION`) |
| `3` | `1` | `msg_type` | `uint8_t` | Valid opcode for active channel mode (`DGRAM`, `PIPE`, or `UNIFIED`) |
| `4` | `2` | `node_id` | `uint16_t` | Non-zero sender ID (`1 .. 0xFFFE`, `0x0000` invalid) |
| `6` | `2` | `schema_or_cmd` | `uint16_t` | `schema_id`, `cmd_id`, or `blob_type` (keeps 32-bit fields 4-byte aligned) |
| `8` | `4` | `boot_id` | `uint32_t` | Non-zero sender boot epoch (`!= 0`) |
| `12` | `4` | `seq_or_req_id` | `uint32_t` | Monotonic `seq_num` (`dgram`) or `request_id` (`session`) |
| `16` | `4` | `tick_ms` | `uint32_t` | Sender monotonic uptime timestamp (ms) |
| `20` | `3` | `flags_and_len` | `uint24_t` LE | `(flags & 0x0FFF) \| ((payload_len & 0x0FFF) << 12)` (`payload_len <= 4095`) |
| `23` | `1` | `hdr_crc8` | `uint8_t` | `CRC-8K/3` over bytes `[0..22]` (Koopman `0xA6`, normal `0x4D`, reflected `0xB2`, `init=0xFF`, `xorout=0xFF`, `HD=3` up to `247` bits) |
| `24` | `N` | `payload` | `uint8_t[N]` | Sub-header + payload bytes (`N <= effective_max_payload`) |
| `24+N` | `0\|2` | `dst_node_id` | `uint16_t` LE | Present when `ODX_FLAG_ADDRESSED` (`0x0020`) is set (`1..0xFFFE` unicast or `0xFFFF` broadcast; `0` rejected) |
| `24+N+A` | `1\|2\|4` | `trailer_crc` | `uint8\|16\|32` LE | CRC per header `CRC_PROFILE` (`0..3`) over wire bytes `[0 .. 24+N+A)`, where `A = (flags & 0x0020) ? 2 : 0` |

### 2.2. Header Flags (`12` Bits in `flags_and_len[0..11]`)
- `0x0001` (`ODX_FLAG_FRAGMENTED`): fragmented datagram record (`0x02`).
- `0x0002` (`ODX_FLAG_IS_RESPONSE`): response frame (`ACK`, `NACK`, `CMD_PREPARE_ACK`, `SCHEMA_RESP`, `HEARTBEAT` reply).
- `0x0004` (`ODX_FLAG_IDEMPOTENT_HIT`): response replayed from the `16`-slot `request_id` deduplication cache.
- `0x0008` (`ODX_FLAG_HEARTBEAT_ACK`): heartbeat pong marker.
- `0x0010` (`ODX_FLAG_DEFERRED_CRC`): valid on `BLOB_START` when end-to-end `CRC-32C` is supplied in `BLOB_FINISH`.
- `0x0020` (`ODX_FLAG_ADDRESSED`): appends 2-byte Little-Endian `dst_node_id` after `payload` and before `trailer_crc`.
- `0x0040` (`ODX_FLAG_TICK_US`), `0x0080` (`ODX_FLAG_AUTH`), `0x0800`: reserved in `v1.0` (must be `0`).
- `0x0300` (`bits 8..9`, `ODX_FLAG_CRC_MASK`, shift `8`): 2-bit trailer CRC profile index (`0..3`).
- `0x0400` (`bit 10`, `ODX_FLAG_STRICT_HD6`): enforces strict `HD = 6` frame ceilings.
- **Validation & Addressing Rules:**
  - Any non-zero reserved bit (`(flags & 0x08C0) != 0`) is rejected with `BAD_VERSION`.
  - When `ODX_FLAG_ADDRESSED` is set, receivers verify the trailer CRC first, reject `dst_node_id == 0` (`BAD_NODE_ID`), silently drop frames addressed to other unicast IDs without mutating peer/reboot state, accept `0xFFFF` broadcast or local `node_id`, and address replies back to `hdr.node_id`.

### 2.3. Trailer CRC Profiles, Negotiation & Downgrade Guard

| ID | Profile (`odx_crc_profile_t`) | Polynomial (Normal / Koopman / Reflected) | `init` / `xorout` | Size | `"123456789"` | Max Frame (`strict=0` / `1`) |
| :--- | :--- | :--- | :--- | ---: | :--- | :--- |
| `0` | `ODX_CRC32C` *(default)* | `0x1EDC6F41` / `0x8F6E37A0` / `0x82F63B78` | `0xFFFFFFFF` | `4 B` | `0xE3069283` | `4096 B` / `659 B` (`HD=6`) |
| `1` | `ODX_CRC8_FAST` | `0x4D` / `0xA6` / `0xB2` (`CRC-8K/3`) | `0xFF` | `1 B` | `0xD8` | `4096 B` (`HD=2`) / `0` *(rejected)* |
| `2` | `ODX_CRC16_K4` | `0xA2EB` / `0xD175` / `0xD745` (`CRC-16F/4.2`) | `0xFFFF` | `2 B` | `0x4E4C` | `4095 B` (`HD=4`) / `0` *(rejected)* |
| `3` | `ODX_CRC32_K6` | `0x32583499` / `0x992C1A4C` / `0x992C1A4C` | `0xFFFFFFFF` | `4 B` | `0xEEB754CC` | `4096 B` (`HD=6`) / `4096 B` (`HD=6`) |

- **Rank Selection:** `CRC8_FAST (0) < CRC16_K4 (1) < CRC32C (2) < CRC32_K6 (3)`. Handshake selects the **higher rank** requested by either peer (`strict = local_strict || peer_strict`) and clamps `effective_max_frame`.
- **Bootstrap (`0xFF00`) Two-Phase Commit:** before negotiation completes, all `0xFF00` frames use `ODX_CRC32C` (`strict_hd6 = false`). The server stages the agreed profile on `CMD_EXEC(0xFF00)`, transmits `SCHEMA_RESP(0xFF00)` in `ODX_CRC32C`, and activates the agreed profile immediately afterward; the client activates it upon decoding `SCHEMA_RESP(0xFF00)`.
- **Downgrade Guard & Reboot Exception:** once negotiated (or once a peer epoch is locked by a non-bootstrap session frame), byte-stream frames carrying a different CRC profile fail CRC verification unless **all** conditions hold: profile is `ODX_CRC32C`, total frame length `<= 659 B`, `boot_id` differs from `peer_boot_id` (or no peer is latched yet), and `msg_type` is `HEARTBEAT` or a `0xFF00` bootstrap frame. Datagram receivers require exact `crc_profile` match.

---

## 3. Message Types (`msg_type`)

| Code | Name | Domain | Wire Payload & Sub-Header |
| :--- | :--- | :--- | :--- |
| `0x01` | `ODX_MSG_TELEMETRY_BATCH` | `dgram` / `unified` | Fixed-size telemetry batch (`8 B` batch hdr + `N * [tick_ms(4), rec]`) |
| `0x02` | `ODX_MSG_TELEMETRY_FRAG` | `dgram` / `unified` | Fragmented record (`12 B` frag hdr + slice, `<= 64` parts) |
| `0x10` | `ODX_MSG_HEARTBEAT` | `session` / `unified` | Bidirectional liveness ping / pong (`0 B`) |
| `0x11` | `ODX_MSG_ACK` | `session` / `unified` | Positive acknowledgment (`int32_t status` `4 B`, or `0 B` = `OK`) |
| `0x12` | `ODX_MSG_NACK` | `session` / `unified` | Negative acknowledgment (`uint16_t reason`, `uint16_t 0`, `int32_t status`) |
| `0x20` | `ODX_MSG_SCHEMA_REQ` | `session` / `unified` | Query struct schema, `0xFF00` HELLO, `0xFE01..0xFEFF` enum, or `0x8000\|cursor` BROWSE |
| `0x21` | `ODX_MSG_SCHEMA_RESP` | `session` / `unified` | Definite-length `micro-CBOR` schema, HELLO, enum dictionary, or BROWSE page |
| `0x30` | `ODX_MSG_CMD_EXEC` | `session` / `unified` | Immediate command (`0xFF00` HELLO, `0xFF01` param write, `0xFF02` stream cfg, `0xFF03` event push, or user `1..0x7FFF`) |
| `0x31` | `ODX_MSG_CMD_PREPARE` | `session` / `unified` | SBO Phase 1 (`cmd_id`, optional `micro-CBOR` payload) |
| `0x32` | `ODX_MSG_CMD_PREPARE_ACK` | `session` / `unified` | SBO armed token (`uint64_t prepare_token` LE, `uint32_t sbo_ttl_ms` LE) |
| `0x33` | `ODX_MSG_CMD_COMMIT` | `session` / `unified` | SBO Phase 2 (`uint64_t prepare_token` LE) |
| `0x34` | `ODX_MSG_CMD_CANCEL` | `session` / `unified` | Disarm armed SBO state (`0 B`) |
| `0x40` | `ODX_MSG_BLOB_START` | `session` / `unified` | Begin bulk transfer (`uint32_t total_size` LE, `uint32_t expected_crc32c` LE) |
| `0x41` | `ODX_MSG_BLOB_CHUNK` | `session` / `unified` | Sequential chunk (`uint32_t offset` LE, `uint16_t data_len` LE, `uint16_t 0`, `data`) |
| `0x42` | `ODX_MSG_BLOB_FINISH` | `session` / `unified` | Finalize transfer (`uint32_t total_size` LE, `uint32_t crc32c` LE) |
| `0x43` | `ODX_MSG_BLOB_ABORT` | `session` / `unified` | Abort active transfer (`int32_t reason` `4 B`, or `0 B` = `REJECTED`) |
| `0x44` | `ODX_MSG_BUF_SINGLE` | `session` / `unified` | Single-frame buffer write (`0 .. effective_max_payload` raw bytes, `ACK`/`NACK`) |

---

## 4. Datagram & Built-In Telemetry Records

- **`ODX_MSG_TELEMETRY_BATCH` (`0x01`):** `8 B` header `[rec_size(u16), rec_count(u16), ttl_ms(u16), reserved(u16=0)]` + `rec_count` items `[rec_tick_ms(u32), rec_data(rec_size)]`. Enforces `boot_id != 0`, a 64-packet sliding replay window, and relative `ttl_ms` freshness (`0` disables TTL expiry).
- **`ODX_MSG_TELEMETRY_FRAG` (`0x02`):** `12 B` header `[group_id(u32), total_size(u16), part_idx(u16), part_total(u16 <= 64), ttl_ms(u16)]`; non-final parts carry `effective_max_payload - 12 B` (`total_size <= 65 535 B`).
- **`ODX_LINK_SCHEMA_STREAM` (`0xFF10`):** fixed `12 B` scalar sample `[id(u16), val_type(u8), reserved(u8=0), scalar_le(8)]`.
- **`ODX_LINK_SCHEMA_LOG` (`0xFF11`):** `[lvl(u8: 0..4), len(u8 <= 240), utf8_bytes(len)]`; embedded `0x00` bytes are invalid.

---

## 5. Stream Resync, Discovery, `micro-CBOR`, `SBO` & `QoS`

- **Sliding `+1 B` Stream Resync:** on any `hdr_crc8` or trailer CRC failure inside the RX ring (`>= 2 * effective_max_frame`), stream search advances **`+1 B`** past candidate `0x4F 0x58`; stalled partial frames expire after `rx_assembly_timeout_ms` (`500 ms` default).
- **Discovery Handshake (`0xFF00`):**
  - `CMD_EXEC(0xFF00)` sends `{"dgram_ep": u16, "dgram_mtu": u16, "pipe_mtu": u16, "crc": u8, "strict_hd6": 0|1}` (or compact `{"dgram_ep": u16}` on minimum-MTU links).
  - `SCHEMA_RESP(0xFF00)` replies with `{"node_id": u16, "dgram_ep": u16, "count": u16, "dgram_mtu": u16, "pipe_mtu": u16, "crc": u8, "strict_hd6": 0|1, "hash": u64}` when payload capacity `>= 90 B`, or `{"node_id", "dgram_ep", "count"}` below `90 B`.
- **Canonical 64-Bit FNV-1a `catalog_hash` (`0-RTT` Cache):**
  - Offset basis `0xCBF29CE484222325`, prime `0x100000001B3`; zero result normalizes to `1`.
  - Hashes `u16 pub_count` (LE), then per published entry: `id`, `kind`, `val_type`, published `flags`, `init_period_ms` / `min_period_ms` (`0` unless `STREAM`), `strlen(name)` + `name`, `has_limits` (+ canonical `min_val`/`max_val` normalizing `-0.0 -> +0.0`), `unit_code` (`u16` LE), `si_prefix` (`i8`), and `enum_id` (`u16` LE, `0` if none).
  - For entries with an enum dictionary, also hashes `u8 strlen(type_name)` + `type_name`, `u8 count`, and each `(i64 val LE, u8 strlen(label), label)`. Live parameter values and runtime rate changes are excluded. Matching `(node_id, count, hash != 0)` skips `BROWSE` and enum queries on reconnect.
- **Paginated `BROWSE` (`0x8000 | cursor`, `cursor <= 0x7DFF`):**
  - Returns `{"total": u16, "next": u16, "items": [...]}` with required entry keys `id`, `kind`, `type`, `flags`, `period`, `name`, plus optional `"min_period"`, `"min"`/`"max"`, `"val"`, `"u"` (`unit_code != 0`), `"p"` (`si_prefix` in `[-24..24]`, requires `"u"`), and `"e"` (`enum_id` in `1..255`).
- **Enum Dictionary Schemas (`0xFE01 .. 0xFEFF`):**
  - `SCHEMA_REQ(0xFE00 | enum_id)` returns `{"name": <text>, "items": [val_0, <text_0>, ...]}` (`int64` + UTF-8 label pairs, unique values and non-empty labels). Unregistered `enum_id` or cursors `> 0x7DFF` return `NACK(SCHEMA_UNKNOWN)`.
  - Writes to read-only parameters return `NACK(READ_ONLY)`; values outside `[min, max]` or outside the entry's enum set return `NACK(OUT_OF_RANGE)`.

### 5.1. `micro-CBOR` Rules, Payloads & `NACK` Reasons
All CBOR maps/arrays use definite-length RFC 8949 encoding; indefinite-length items, non-finite floats (`NaN`/`±Inf`), and embedded `0x00` bytes in text strings are rejected; unknown map keys are skipped for forward compatibility:
1. **Struct Schema (`SCHEMA_RESP`, `1..0x7FFF`):** `{"id": u16, "sz": u16, "f": [[field_id(u16), type(u8), offset(u16), size(u16), name(text)], ...]}`.
2. **Parameter Read (`SCHEMA_REQ` / `RESP`, `1..0x7FFF`):** `0 B` request; `{"id": u16, "val": <scalar>}` response.
3. **Parameter Write (`CMD_EXEC` / `PREPARE`, `0xFF01`):** `{"id": u16, "val": <scalar>}`.
4. **Stream Rate & Loss (`CMD_EXEC`, `0xFF02`):** `{"id": u16, "period": u32}` or `{"rx_lost": u64}`.
5. **User Command (`CMD_EXEC` / `PREPARE`, `1..0x7FFF`):** `0 B` (`arg = 0`) or `{"arg": i64}`.
- **`SBO`, `BUF_SINGLE`, `BLOB` & `NACK` Codes (`odx_nack_reason_t`, `0..20`):**
  - `SBO` disarms immediately on any token, command, or TTL mismatch; `16`-slot `request_id` cache replays `ODX_FLAG_IDEMPOTENT_HIT`.
  - `BUF_SINGLE` (`0x44`) carries single-frame payloads directly; larger transfers use `BLOB_START` / `CHUNK` / `FINISH` (`BLOB_ABORT` requires matching `schema_or_cmd == active blob_type`, else `NACK(BLOB_STATE)`).
  - `NACK` codes: `0=NONE`, `1=BAD_VERSION`, `2=BAD_MSG_TYPE`, `3=BAD_NODE_ID`, `4=BAD_LENGTH`, `5=BAD_CRC`, `6=INVALID_PAYLOAD`, `7=NOT_FINITE`, `8=SBO_NOT_ARMED`, `9=SBO_BAD_TOKEN`, `10=SBO_CMD_MISMATCH`, `11=SBO_EXPIRED`, `12=SCHEMA_UNKNOWN`, `13=BLOB_STATE`, `14=BLOB_OFFSET`, `15=BLOB_CRC`, `16=REJECTED`, `17=OUT_OF_RANGE`, `18=READ_ONLY`, `19=TOO_LARGE`, `20=BUSY`.

### 5.2. Per-Signal QoS & Reliable Event Fallback (`0xFF03`)
- Catalog flag **`ODX_LINK_RELIABLE = 0x40U`** selects ordered `KEEP_ALL` delivery instead of default `BEST_EFFORT` (`KEEP_LAST(1)`).
- Over reliable byte-stream transports (`ODX_TRANSPORT_CAP_RELIABLE_PIPE = 0x01U`), `0x01` / `0x02` telemetry records for reliable streams travel over the reliable stream while best-effort streams use the fast datagram path.
- Over unconfirmed or half-duplex links without stream ARQ, reliable updates use acknowledged session command **`0xFF03`** (`CMD_EXEC -> ACK`, retried idempotently with identical `request_id` and `orig_tick_ms`):
  - Binary payload: `[kind(u8), orig_tick_ms(u32 LE), record...]` where `kind == 1` carries a `12 B` scalar sample (`17 B` total) and `kind == 2` carries `[level(u8: 0..4), text_len(u8 <= 240), utf8[text_len]]` (`7..247 B` total).

---

## 6. Optional Module Wire & Storage Formats (`Micro-ARQ`, `Scope`, `Persist`, `OTA`)

- **Selective-Repeat `Micro-ARQ` (`AQ`, `0x5141` LE):** `12 B` header `[magic(u16=0x5141), flags(u8), seq(u8), ack_seq(u8), sack_mask(u8), epoch_id(u16 != 0), payload_len(u16), peer_tag(u8), hdr_crc8(u8)]` + `payload[payload_len]` + `trailer_crc` (`1/2/4 B`). `flags[0..1]`: `0=DATA`, `1=ACK`, `2=RST_SYN`, `3=RST_ACK`; `flags[2..3]`: `crc_profile`; `0x10`: `ACK_VALID`; `0x20`: `NEED_ACK`. Full-duplex `RS-422` links demultiplex `0x4F 0x58` (`OX`) and `0x41 0x51` (`AQ`) frames concurrently on one pair.
- **Oscilloscope Capture (`XOSP`, `0x50534F58` LE):** `24 B` header `[magic(u32), version(u16=1), ch_count(u16), valid_rows(u32), pre_trig_index(u32), decimation(u32), row_stride(u32)]` + `ch_count * 4 B` channel descriptors `[channel_id(u16), val_type(u8), row_offset(u8)]` + `valid_rows` rows `[timestamp_ms(u32), packed LE scalars]`.
- **Dual-Slot Parameter Store (`OXNV`, `0x564E584F` LE):** `24 B` header `[magic(u32), version(u16=1), entry_count(u16), generation(u32 != 0), catalog_hash(u64), payload_len(u16), reserved(u16=0)]` + records `[param_id(u16), val_type(u8), val_len(u8), scalar_le]` + trailing `CRC-32C` (`u32`).
- **Headerless Streaming OTA (`ordatrix::ota`):** streams raw image bytes starting at offset `0` over `BLOB_START` / `CHUNK` / `FINISH` (or `BUF_SINGLE`) with no protocol-imposed image header, enforcing `1 <= total_size <= max_image_size` prior to flash erase, contiguous chunk offsets, end-to-end `CRC-32C`, optional cryptographic `verify_image`, and `SBO` commit.
