**Language:** **English** | [Русский](SECURITY.ru.md)

# Security Policy

## Supported Versions

| Version | Supported | Verification & Sanitizer Coverage |
| --- | :---: | --- |
| `1.0.x` | Yes | Initial public release; tested under `ASan`, `UBSan`, `TSan`, `libFuzzer`, and `CodeQL` |

---

## Reporting a Vulnerability

**Please do not report security vulnerabilities in public GitHub issues or pull requests.**

Report suspected vulnerabilities privately to the author and maintainer **Andrey Sablin (`@flichet`)**:
- **Email:** `flichet@gmail.com`
- **Subject prefix:** `[SECURITY][libordatrix]`

Please include in your report:
1. Affected version or commit hash (`include/ordatrix/odx_version.h`).
2. Reproducible input triggering the issue (raw frame bytes, `micro-CBOR` payload, `BLOB` sequence, or `amp_shm` ring snapshot).
3. Compiler version, sanitizer output (`ASan` / `UBSan` / `TSan`), and observed failure behavior.

### Response Timeline
- **Acknowledgment:** within **48 hours**.
- **Initial triage & severity assessment:** within **5 business days**.
- **Fix & advisory:** target patch release within **14 days** for confirmed parser, memory-safety, or state-machine vulnerabilities, with reporter credit unless anonymity is requested.

---

## Security Scope & Threat Model

**Ordatrix (`libordatrix`)** assumes an untrusted physical channel ("Black Channel") where any receive path — datagram, byte stream, `micro-CBOR`, shared-memory ring, router, `Micro-ARQ`, `RS-485`, non-volatile parameter loader, or streaming OTA receiver — may be fed arbitrarily corrupted, truncated, reordered, or replayed bytes.

In-scope vulnerabilities include:
- **Memory & parser safety:** out-of-bounds reads or writes, integer overflows, unaligned access UB, or non-terminating loops when parsing frames, catalogs, `BLOB` streams, `micro-CBOR`, `RS-485` boot logs, `OXNV` snapshots, or OTA images.
- **Integrity & state-machine bypasses:** bypassing header (`hdr_crc8`) or trailer CRC verification, CRC profile downgrade protection, `boot_id != 0` epoch checks, replay windows, `ODX_FLAG_ADDRESSED` node filtering, `isfinite()` float checks, or two-phase `SBO` (`Prepare -> Commit`) token and timeout checks.
- **Concurrency & OTA validation:** data races or disconnect-reset flaws in threaded/RTOS adapters (`SocketLink`, `SerialLink`, `threadx`, `netxduo`, `stm32f7`, `amp_shm`), or bypassing pre-erase size limits, `CRC-32C`, or `verify_image` checks in `ordatrix::ota`.

*Note: Link encryption and peer identity authentication (TLS, DTLS, or MAC layers) operate beneath `odx_io.h`; `libordatrix` is responsible for frame integrity, replay protection, strict input validation, and rejecting unverified OTA images before commit.*
