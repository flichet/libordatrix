# SPDX-License-Identifier: Apache-2.0
"""Run Linux LP64, ARM Cortex-M, and AArch64 CI checks locally inside Docker."""

from __future__ import annotations

import argparse
import hashlib
import os
import subprocess
import sys

FETCH_CACHE_VOL = "ordatrix_ci_fetchcache"

CPPCHECK_CMD = (
    "cppcheck -j \"$(nproc)\" --error-exitcode=2 --inline-suppr --std=c11 --language=c "
    "--enable=warning,performance,portability "
    "--suppress=missingIncludeSystem --suppress=unusedStructMember "
    "-I include -I src "
    "-I adapters/router/include -I adapters/arq/include -I adapters/rs485/include "
    "-I adapters/scope/include -I adapters/persist/include -I adapters/ota/include "
    "-I adapters/crc_stm32/include -I adapters/crc_arm_acle/include -I adapters/amp_shm/include "
    "-I adapters/threadx/include -I adapters/netxduo/include -I adapters/stm32f7/include "
    "-I tests/mocks/threadx -I tests/mocks/netxduo -I tests/mocks/stm32f7 "
    "src adapters/router/src adapters/arq/src adapters/rs485/src "
    "adapters/scope/src adapters/persist/src adapters/ota/src "
    "adapters/crc_stm32/src adapters/crc_arm_acle/src adapters/amp_shm/src "
    "adapters/threadx/src adapters/netxduo/src adapters/stm32f7/src"
)

AARCH64_TARGETS = (
    "test_smoke test_core test_crc_adapters test_crc_adapters_cpp "
    "test_amp_shm_c11 test_stm32h7_showcase_mock "
    "test_router_c11 test_router_cpp test_arq_c11 test_arq_blob_cpp "
    "test_rs485_multidrop test_rs485_cpp "
    "test_mcu_modules_c11 test_module_security_c11 test_mcu_modules_cpp"
)

AARCH64_REGEX = (
    "^(test_smoke|test_core|test_crc_adapters|(CrcArmAcleStandaloneCpp|CrcStm32StandaloneCpp)\\..*|"
    "test_amp_shm_c11|test_stm32h7_showcase_mock|test_router_c11|test_arq_c11|test_rs485_multidrop|"
    "test_mcu_modules_c11|test_module_security_c11|(RouterCpp|ArqBlobCpp|Rs485Cpp|McuModulesCpp)\\..*)$"
)


def repo_root() -> str:
    return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def image_tag(dockerfile_path: str) -> str:
    with open(dockerfile_path, "rb") as fh:
        digest = hashlib.sha256(fh.read()).hexdigest()[:8]
    return f"ordatrix-ci:u2404-{digest}"


def ensure_image(root: str, tag: str, rebuild: bool) -> None:
    if not rebuild:
        probe = subprocess.run(
            ["docker", "image", "inspect", tag],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        if probe.returncode == 0:
            print(f"[ci_local] Using cached Docker image: {tag}")
            return
    dc_dir = os.path.join(root, ".devcontainer")
    print(f"[ci_local] Building Docker image {tag} from .devcontainer/Dockerfile ...")
    subprocess.check_call(["docker", "build", "-t", tag, "-f", os.path.join(dc_dir, "Dockerfile"), dc_dir])


def build_container_script(full: bool) -> str:
    lines = [
        "set -euo pipefail",
        "rm -rf /tmp/ws && cp -a /src /tmp/ws && cd /tmp/ws",
        "rm -rf build*",
        "echo '=== [1/7] Clean-Room Gate ==='",
        "python3 scripts/check_clean_room.py",
        "echo '=== [2/7] clang-format-18 ==='",
        "CFMT=\"$(command -v clang-format-18 || command -v clang-format)\"",
        "\"$CFMT\" --version",
        "find include src adapters benchmarks examples fuzz tests -type f "
        "\\( -name '*.c' -o -name '*.h' -o -name '*.cpp' -o -name '*.hpp' \\) -print0 "
        "| xargs -0 \"$CFMT\" --dry-run --Werror",
        "echo '=== [3/7] cppcheck, Lua & Doxygen ==='",
        CPPCHECK_CMD,
        "luac5.4 -p tools/wireshark_odx.lua",
        "doxygen Doxyfile && rm -rf build-docs",
        "echo '=== [4/7] GCC LP64 dev ==='",
        "cmake --preset dev -DFETCHCONTENT_BASE_DIR=/fetchcache",
        "cmake --build --preset dev -j",
        "ctest --preset dev --output-on-failure",
        "echo '=== [5/7] GCC LP64 release (-O3) ==='",
        "cmake --preset release -DFETCHCONTENT_BASE_DIR=/fetchcache",
        "cmake --build --preset release -j",
        "ctest --preset release --output-on-failure",
        "echo '=== [6/7] Clang 18 LP64 asan-ubsan ==='",
        "cmake --preset asan-ubsan -DFETCHCONTENT_BASE_DIR=/fetchcache",
        "cmake --build --preset asan-ubsan -j",
        "ctest --preset asan-ubsan --output-on-failure",
        "echo '=== [7/7] ARM Cortex-M7 / M0+ & AArch64 QEMU ==='",
        "for cpu_dir in cortex-m7:build-arm-m7 cortex-m0plus:build-arm-m0p; do",
        "  cpu=\"${cpu_dir%%:*}\"; bdir=\"${cpu_dir#*:}\"",
        "  cmake -S . -B \"$bdir\" -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-none-eabi.cmake "
        "-DODX_ARM_CPU=\"$cpu\" -DCMAKE_BUILD_TYPE=MinSizeRel -DODX_WARNINGS_AS_ERRORS=ON "
        "-DODX_THREADX_INCLUDE_DIRS=tests/mocks/threadx -DODX_NETXDUO_INCLUDE_DIRS=tests/mocks/netxduo "
        "-DODX_STM32F7_INCLUDE_DIRS=tests/mocks/stm32f7",
        "  cmake --build \"$bdir\" -j",
        "done",
        "cmake -S . -B build-aarch64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake "
        "-DCMAKE_BUILD_TYPE=Release -DODX_WARNINGS_AS_ERRORS=ON -DFETCHCONTENT_BASE_DIR=/fetchcache "
        "-DODX_BUILD_EXAMPLES=OFF -DODX_BUILD_FUZZ=OFF -DODX_BUILD_BENCHMARKS=OFF",
        f"cmake --build build-aarch64 --target {AARCH64_TARGETS} -j",
        f"ctest --test-dir build-aarch64 --output-on-failure -R \"{AARCH64_REGEX}\"",
    ]
    if full:
        lines.extend([
            "echo '=== [FULL 1/7] GCC gcov coverage gate ==='",
            "cmake -S . -B build-gcc-cov -G Ninja -DCMAKE_BUILD_TYPE=Debug -DODX_ENABLE_COVERAGE=ON "
            "-DFETCHCONTENT_BASE_DIR=/fetchcache",
            "cmake --build build-gcc-cov --target coverage -j",
            "echo '=== [FULL 2/7] install + pkg-config + find_package + add_subdirectory + CPack ==='",
            "rm -rf /tmp/odx-install /tmp/odx-consumer /tmp/odx-subproj",
            "cmake --install build-release --prefix /tmp/odx-install",
            "if find /tmp/odx-install -iname '*unity*' | grep -q .; then echo 'Unity leaked!'; exit 1; fi",
            "PC_DIR=\"$(dirname \"$(find /tmp/odx-install -name 'ordatrix.pc' | head -n1)\")\"",
            "for mod in '' '-router' '-arq' '-rs485' '-scope' '-persist' '-ota' "
            "'-socket' '-serial' '-amp-shm' '-crc-stm32' '-crc-arm-acle'; do",
            "  PKG_CONFIG_PATH=\"$PC_DIR\" pkg-config --exists --cflags --libs \"ordatrix${mod}\" >/dev/null",
            "done",
            "mkdir -p /tmp/odx-consumer /tmp/odx-subproj",
            "cat > /tmp/odx-consumer/main.cpp << 'EOF'\n"
            "#include \"ordatrix/ordatrix.hpp\"\n"
            "#include \"ordatrix/odx_router.h\"\n"
            "#include \"ordatrix/odx_arq.h\"\n"
            "#include \"ordatrix/odx_rs485.h\"\n"
            "#include \"ordatrix/odx_scope.h\"\n"
            "#include \"ordatrix/odx_persist.h\"\n"
            "#include \"ordatrix/odx_ota.h\"\n"
            "int main() { return odx_version_string() ? 0 : 1; }\nEOF",
            "cat > /tmp/odx-consumer/CMakeLists.txt << 'EOF'\n"
            "cmake_minimum_required(VERSION 3.22)\n"
            "project(odx_consumer LANGUAGES C CXX)\n"
            "find_package(Ordatrix 1.0.0 EXACT CONFIG REQUIRED COMPONENTS ordatrix cpp router router_cpp arq arq_cpp "
            "rs485 rs485_cpp scope scope_cpp persist persist_cpp ota ota_cpp socket socket_cpp serial serial_cpp "
            "amp_shm amp_shm_cpp crc_stm32 crc_stm32_cpp crc_arm_acle crc_arm_acle_cpp)\n"
            "add_executable(consumer main.cpp)\n"
            "target_link_libraries(consumer PRIVATE ordatrix::ordatrix ordatrix::cpp ordatrix::router "
            "ordatrix::router_cpp ordatrix::arq ordatrix::arq_cpp ordatrix::rs485 ordatrix::rs485_cpp "
            "ordatrix::scope ordatrix::scope_cpp ordatrix::persist ordatrix::persist_cpp ordatrix::ota "
            "ordatrix::ota_cpp ordatrix::socket ordatrix::socket_cpp ordatrix::serial ordatrix::serial_cpp "
            "ordatrix::amp_shm ordatrix::amp_shm_cpp ordatrix::crc_stm32 ordatrix::crc_stm32_cpp "
            "ordatrix::crc_arm_acle ordatrix::crc_arm_acle_cpp)\nEOF",
            "cmake -S /tmp/odx-consumer -B /tmp/odx-consumer/build -G Ninja -DCMAKE_PREFIX_PATH=/tmp/odx-install",
            "cmake --build /tmp/odx-consumer/build -j && /tmp/odx-consumer/build/consumer",
            "cp /tmp/odx-consumer/main.cpp /tmp/odx-subproj/main.cpp",
            "cat > /tmp/odx-subproj/CMakeLists.txt << 'EOF'\n"
            "cmake_minimum_required(VERSION 3.22)\n"
            "project(odx_subproj LANGUAGES C CXX)\n"
            "add_subdirectory(\"${ODX_SRC_DIR}\" ordatrix_sub)\n"
            "if(TARGET test_smoke OR TARGET fuzz_odx_cbor OR TARGET bench_core)\n"
            "  message(FATAL_ERROR \"Dev targets leaked!\")\nendif()\n"
            "add_executable(subconsumer main.cpp)\n"
            "target_link_libraries(subconsumer PRIVATE ordatrix::ordatrix ordatrix::cpp ordatrix::router_cpp "
            "ordatrix::arq_cpp ordatrix::rs485_cpp ordatrix::scope_cpp ordatrix::persist_cpp ordatrix::ota_cpp "
            "ordatrix::socket ordatrix::socket_cpp ordatrix::serial ordatrix::serial_cpp ordatrix::amp_shm "
            "ordatrix::amp_shm_cpp ordatrix::crc_stm32 ordatrix::crc_stm32_cpp ordatrix::crc_arm_acle "
            "ordatrix::crc_arm_acle_cpp)\nEOF",
            "cmake -S /tmp/odx-subproj -B /tmp/odx-subproj/build -G Ninja -DODX_SRC_DIR=/tmp/ws",
            "cmake --build /tmp/odx-subproj/build -j && /tmp/odx-subproj/build/subconsumer",
            "(cd build-release && cpack -G TGZ)",
            "echo '=== [FULL 3/7] clang-tidy-18 ==='",
            "CTIDY=\"$(command -v clang-tidy-18 || command -v clang-tidy)\"",
            "\"$CTIDY\" -p build-asan-ubsan src/*.c $(ls adapters/*/src/*.c | grep -v odx_serial_win.c) "
            "tests/test_cpp.cpp tests/test_flat_api_all_facades.cpp",
            "echo '=== [FULL 4/7] TSan ==='",
            "cmake --preset tsan -DFETCHCONTENT_BASE_DIR=/fetchcache",
            "cmake --build --preset tsan -j",
            "ctest --preset tsan --output-on-failure "
            "-R 'Conc|AmpShm|CppLogAndBlob|SocketLinkAtomic|SerialLinkAtomic|ThreadxAdapter|NetxDuoAdapter|Stm32f7Adapter|OneButtonCpp'",
            "echo '=== [FULL 5/7] libFuzzer ==='",
            "cmake --preset fuzz -DFETCHCONTENT_BASE_DIR=/fetchcache",
            "cmake --build --preset fuzz -j",
            "ctest --preset fuzz --output-on-failure",
            "echo '=== [FULL 6/7] LLVM Coverage ==='",
            "cmake --preset coverage -DFETCHCONTENT_BASE_DIR=/fetchcache",
            "cmake --build --preset coverage -j",
            "echo '=== [FULL 7/7] Static Footprint & Zero-RAM ==='",
            "python3 scripts/measure_footprint.py --check-zero-ram",
        ])
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description="Run local Linux LP64 / ARM / AArch64 CI via Docker.")
    parser.add_argument("--full", action="store_true", help="Also run release, clang-tidy, TSan, fuzz, coverage, footprint.")
    parser.add_argument("--rebuild-image", action="store_true", help="Force rebuild of the cached Docker image.")
    args = parser.parse_args()

    root = repo_root()
    tag = image_tag(os.path.join(root, ".devcontainer", "Dockerfile"))
    ensure_image(root, tag, args.rebuild_image)

    script = build_container_script(args.full)
    cmd = [
        "docker", "run", "--rm", "-i",
        *(["--security-opt", "seccomp=unconfined"] if args.full else []),
        "-v", f"{root}:/src:ro",
        "-v", f"{FETCH_CACHE_VOL}:/fetchcache",
        tag, "bash", "-s",
    ]
    print(f"[ci_local] Running {'FULL' if args.full else 'FAST'} Linux LP64 suite in {tag} ...")
    res = subprocess.run(cmd, input=script.encode("utf-8"))
    return res.returncode


if __name__ == "__main__":
    sys.exit(main())
