# AGENTS.md — Project Overview & Agent Navigation (`libordatrix`)

**Ordatrix** (`libordatrix`) is a deterministic industrial binary protocol and cross-platform reference library written in pure **C11** (`extern "C"`) with a header-only **C++20** facade (`include/ordatrix/ordatrix.hpp`, `namespace odx`) for real-time telemetry, self-describing configuration, command execution, and bulk buffer transfers over datagram and byte-stream channels.

---

## 1. Project Goals

1. **Self-describing catalog without external codegen:** nodes publish a live binary catalog of parameters, commands, streams, and buffers on connect (cached via schema hash), while runtime frames carry compact numeric IDs without `.a2l`, `.idl`, `.dsdl`, or `.proto` files.
2. **Deterministic footprint across all compute scales:** `0 malloc`, bounded response latency, and caller-sized memory proportional to the workload — from small microcontrollers with hundreds of bytes of buffer RAM to multi-threaded servers.
3. **Black-Channel resilience and data freshness:** mathematically verified frame integrity over noisy links, two-phase `Select-Before-Operate` (`SBO`) command safety, optional command authentication, and low-age real-time telemetry without stale FIFO buildup.
4. **Transport independence:** identical application logic across OS sockets, industrial Ethernet (`10BASE-T1S`), serial buses, `CAN XL`, USB, and shared memory.

---

## 2. Repository Map & Canonical Documents

- `include/ordatrix/`, `src/` — pure C11 core + C++20 wrapper (`0` OS/MCU/network headers, `0` heap, `0` mutable static globals; all environment I/O inverted via `include/ordatrix/odx_io.h`).
- `adapters/*`, `examples/platforms/` — optional OS/RTOS/HAL adapters (`cmake/adapters.cmake`), optional zero-heap embedded service modules (`cmake/modules.cmake`), and reference platform integrations.
- `CONTRIBUTING.md` (`CONTRIBUTING.ru.md`) — **primary engineering rules**, evidence-based justification policy, code/memory standards, and verification gates.
- `docs/wire_spec.md` — canonical active wire protocol specification (source of truth alongside `include/ordatrix/*.h`).
- `docs/integration_guide.md` — integration guide, adapter usage, and verified `Flash` / `RAM` footprint tables.
- `docs/road_map.md` — architecture roadmap and planned release stages (do not confuse future planned modules with already implemented APIs).

---

## 3. Operational Rules for Agents

1. **Verify before editing:** read `CONTRIBUTING.md` and `docs/wire_spec.md` before changing code or specifications. Base every constant, limit, and design choice on verifiable facts; clarify ambiguous requirements with the user before modifying code.
2. **Quick verification commands:**
   - clean-room & hygiene gate: `python3 scripts/check_clean_room.py` (Windows: `python scripts/check_clean_room.py`);
   - footprint & zero-RAM verification: `python3 scripts/measure_footprint.py --check-zero-ram` and `doxygen Doxyfile`;
   - build & test (Ninja): `cmake --preset dev && cmake --build --preset dev -j && ctest --preset dev --output-on-failure` (single test: `ctest --test-dir build-dev -R <name> --output-on-failure`; release: `release` preset);
   - containerized Ubuntu 24.04 (`LP64` + `ARM` + `AArch64`, `.devcontainer/`): `python3 scripts/ci_local.py` (`python scripts/ci_local.py` on Windows; `--full` for the full CI matrix).
3. **Language & synchronization policy:** reply in the user's language; write all code, comments, Doxygen, commit messages (`Conventional Commits`), `AGENTS.md`, and `docs/*.md` in English; keep bilingual root pairs (`README*.md`, `CONTRIBUTING*.md`, `SECURITY*.md`, `CODE_OF_CONDUCT*.md`, `CHANGELOG*.md`) strictly synchronized.
4. **Git discipline:** one commit per logical task after passing the pre-commit gate in `CONTRIBUTING.md`. **Never run `git push` or destructive git commands without explicit user instruction.**
