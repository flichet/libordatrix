**Language:** **English** | [Русский](CONTRIBUTING.ru.md)

# Contributing & Engineering Guidelines (`libordatrix`)

This document defines the engineering, coding, verification, and commit standards for `libordatrix`. The binary protocol specification lives in [`docs/wire_spec.md`](docs/wire_spec.md). By submitting a contribution, you agree to [`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md) and license your work under `Apache-2.0`. Report parser or state-machine vulnerabilities privately per [`SECURITY.md`](SECURITY.md) — never in public issues or pull requests.

---

## 1. Technical Justification

Arbitrary magic constants, guesswork, and unverified hardware or performance claims are prohibited in code, headers, and documentation. Every numeric limit, threshold, algorithm, or timeout must trace to at least one verifiable source:

1. **Type or frame-field bit width** with explicit overflow checks at boundaries.
2. **Mathematical derivation** with no hidden degradation across the declared operating range.
3. **Published industry or protocol standard.**
4. **Reproducible measurement or hardware manual** (`scripts/measure_footprint.py`, `benchmarks/`, or silicon reference documentation separating physical-layer limits from software overhead).

---

## 2. Layer Isolation & Clean-Room Hygiene

1. **Project independence:** never reference external or dependent projects, customers, proprietary hardware, internal infrastructure, private domains/IPs, local host paths, or credentials anywhere in code, tests, docs, CMake, scripts, branch names, or commit messages.
2. **Core isolation:** `include/ordatrix/` and `src/` must contain **zero references** to MCU/CPU families, OS/RTOS names, network stacks, transport protocol names, or platform headers (`<windows.h>`, `<sys/socket.h>`, `<unistd.h>`, `<pthread.h>`, `<arm_acle.h>`, CMSIS). Isolated core tests, `fuzz/`, `benchmarks/`, and `docs/wire_spec.md` must remain free of network transport coupling. All environment I/O flows through `include/ordatrix/odx_io.h`.
3. **Adapter boundary & zero runtime dependencies:** OS calls, CPU intrinsics, memory barriers, and peripheral registers live exclusively in optional targets under `adapters/*` (`cmake/adapters.cmake`, `cmake/modules.cmake`) and platform examples under `examples/platforms/*`. Neither the core nor adapters may pull third-party runtime dependencies (test frameworks are fetched only when `ODX_BUILD_TESTS=ON`).
4. **Naming & repository hygiene:** C symbols use `odx_` / `ODX_`, C++ types use `namespace odx`, and CMake targets use `ordatrix::*`. Name files, targets, test suites, and symbols after the subsystem or protocol behavior — never after roadmap stages, release numbers, or bugfix batches. Build and coverage outputs (`build*`, `*.profraw`, `*.profdata`, `test-results/`) must never be committed; external URLs in docs are checked against the allowlist in `scripts/check_clean_room.py`.

---

## 3. Code, Memory, ABI & Versioning Standards

- **Language, formatting & API docs:** pure C11 (`-std=c11`) core and header-only C++20 (`include/ordatrix/ordatrix.hpp`) facade. Builds must pass with zero warnings under `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` (`/W4 /WX` on MSVC), match `.clang-format` (`SortIncludes: Never` preserves platform header order in adapters), and pass `doxygen Doxyfile` cleanly.
- **Memory & stack discipline:** no `malloc` / `calloc` / `realloc` / `free`, no `alloca` or VLAs, and no mutable global or `static` state in core or embedded modules. Buffers are caller-owned; never embed max-MTU frame buffers inside context structs or allocate frame buffers on the stack (enforced via `-Wstack-usage=384 -Werror` across all embedded C11 targets under GCC).
- **Binary serialization & state machines:** use fixed-width integer types (`<stdint.h>`), explicit byte-level or `memcpy` serialization without unaligned pointer casts, and `_Static_assert` / `static_assert` layout checks. Every asynchronous transaction and stream frame assembly path must enforce a bounded timeout and clean disconnect reset.
- **SemVer 2.0.0 & version sync:** `1.x` releases preserve `proto_ver = 1` binary frame compatibility and public API backward compatibility; breaking changes require discussion in a GitHub Issue first. Keep the version synchronized across:
  - build & metadata: `CMakeLists.txt`, `include/ordatrix/odx_version.h`, `Doxyfile`, `CITATION.cff`, `sonar-project.properties`, `tools/wireshark_odx.lua`, `.github/ISSUE_TEMPLATE/bug_report.yml`;
  - documentation: `CHANGELOG*.md`, `README*.md`, `SECURITY*.md`, `docs/integration_guide.md`, and `llms.txt`.
- **File limits & SPDX headers:** every tracked file must be **`<= 500` lines** and use **`LF` (`\n`)** line endings. Line 1 of every C/C++ source or header, linker script, `CMakeLists.txt`, `Doxyfile`, `.cmake`, `.lua`, `.py`, `.in`, `.devcontainer/Dockerfile`, and YAML workflow/config file must carry `SPDX-License-Identifier: Apache-2.0`.

---

## 4. Artifact Synchronization & Coverage

- **Cohesive updates:** changes to frame layouts, public APIs, or struct sizes must update `docs/wire_spec.md`, memory tables in `docs/integration_guide.md` (`scripts/measure_footprint.py`), bilingual root docs (`README*.md`), `tools/wireshark_odx.lua`, fuzzers, and unit tests together.
- **Coverage target:** core sources (`src/` + `include/ordatrix/`) must stay at **`>= 98.0%` line coverage** and **`>= 95.0%` branch coverage**, including negative tests for corrupted headers/trailers, short buffers, aborts, and timeouts.

---

## 5. Commit Workflow & Verification Gates

Keep one logical change per commit with English **Conventional Commits** messages (`feat(core): ...`, `fix(serial): ...`, `docs: ...`, `test(fuzz): ...`).

### Tier A — Mandatory Pre-Commit Check (Any Host OS)

```bash
# 1. Clean-room, SPDX, 500-line limit, LF line endings, and version sync check
python3 scripts/check_clean_room.py   # Windows: python scripts/check_clean_room.py

# 2a. Warnings-as-errors build + test suite (Linux / macOS / Windows with Ninja)
cmake --preset dev && cmake --build --preset dev -j && ctest --preset dev --output-on-failure

# 2b. Visual Studio alternative on Windows (without Ninja)
cmake -S . -B build-msvc -DODX_WARNINGS_AS_ERRORS=ON && cmake --build build-msvc --config Debug --parallel && ctest --test-dir build-msvc -C Debug --output-on-failure
```

Verify `git status` is clean (`build*` directories remain untracked) and review `git diff --cached` before committing.

### Tier B — Full CI Matrix (Linux / WSL / Docker)

To run the complete Ubuntu 24.04 (`LP64` + `ARM` + `AArch64`) verification environment from Windows, macOS, or Linux in one command via Docker (or inside `.devcontainer/`), run `python3 scripts/ci_local.py` (`python scripts/ci_local.py` on Windows; pass `--full` for all 14 CI stages):

```bash
# Release (-O3) and Clang memory, UB, and thread sanitizers
cmake --preset release && cmake --build --preset release -j && ctest --preset release --output-on-failure
cmake --preset asan-ubsan && cmake --build --preset asan-ubsan -j && ctest --preset asan-ubsan --output-on-failure
cmake --preset tsan && cmake --build --preset tsan -j && ctest --preset tsan --output-on-failure

# Source coverage, bare-metal Cortex-M7 / Cortex-M0+ cross-builds, Doxygen, Lua check, and footprint gate
cmake --preset coverage && cmake --build --preset coverage -j
cmake -S . -B build-m7 -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-none-eabi.cmake -DODX_ARM_CPU=cortex-m7 -DODX_WARNINGS_AS_ERRORS=ON && cmake --build build-m7 -j
cmake -S . -B build-m0p -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-none-eabi.cmake -DODX_ARM_CPU=cortex-m0plus -DODX_WARNINGS_AS_ERRORS=ON && cmake --build build-m0p -j
doxygen Doxyfile && luac5.4 -p tools/wireshark_odx.lua && python3 scripts/measure_footprint.py --check-zero-ram
```
