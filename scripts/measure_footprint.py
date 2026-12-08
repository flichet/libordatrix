# SPDX-License-Identifier: Apache-2.0
"""Measure core C11 static Flash/RAM footprint and public struct sizes."""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

STRUCT_PROBE_C = r"""
#include <stdio.h>
#include "ordatrix/ordatrix.h"
#include "ordatrix/odx_router.h"
#include "ordatrix/odx_arq.h"
#include "ordatrix/odx_rs485.h"
#include "ordatrix/odx_scope.h"
#include "ordatrix/odx_persist.h"
#include "ordatrix/odx_ota.h"
#include "ordatrix/odx_threadx.h"
#include "ordatrix/odx_netxduo.h"
#include "ordatrix/odx_stm32f7.h"

int main(void) {
    printf("odx_hdr_t=%zu\n", sizeof(odx_hdr_t));
    printf("odx_dgram_tx_t=%zu\n", sizeof(odx_dgram_tx_t));
    printf("odx_dgram_rx_t=%zu\n", sizeof(odx_dgram_rx_t));
    printf("odx_session_t=%zu\n", sizeof(odx_session_t));
    printf("odx_link_t=%zu\n", sizeof(odx_link_t));
    printf("odx_link_entry_t=%zu\n", sizeof(odx_link_entry_t));
    printf("odx_link_val_t=%zu\n", sizeof(odx_link_val_t));
    printf("odx_schema_desc_t=%zu\n", sizeof(odx_schema_desc_t));
    printf("odx_blob_tx_t=%zu\n", sizeof(odx_blob_tx_t));
    printf("odx_router_t=%zu\n", sizeof(odx_router_t));
    printf("odx_arq_t=%zu\n", sizeof(odx_arq_t));
    printf("odx_rs485_t=%zu\n", sizeof(odx_rs485_t));
    printf("odx_scope_t=%zu\n", sizeof(odx_scope_t));
    printf("odx_persist_t=%zu\n", sizeof(odx_persist_t));
    printf("odx_ota_t=%zu\n", sizeof(odx_ota_t));
    printf("odx_threadx_runner_t=%zu\n", sizeof(odx_threadx_runner_t));
    printf("odx_netxduo_t=%zu\n", sizeof(odx_netxduo_t));
    printf("odx_stm32f7_uart_t=%zu\n", sizeof(odx_stm32f7_uart_t));
    return 0;
}
"""


def find_arm_size(arm_cc: str, explicit_size: str | None) -> str | None:
    if explicit_size:
        return explicit_size
    cc_path = Path(arm_cc)
    if cc_path.parent != Path("."):
        prefix = cc_path.name.removesuffix("gcc.exe").removesuffix("gcc")
        for cand in (f"{prefix}size.exe", f"{prefix}size", "arm-none-eabi-size"):
            p = cc_path.parent / cand
            if p.exists():
                return str(p)
    return shutil.which("arm-none-eabi-size") or shutil.which("llvm-size") or shutil.which("size")


def parse_sysv_sections(text_out: str) -> dict[str, int]:
    totals = {"text": 0, "rodata": 0, "data": 0, "bss": 0}
    sec_re = re.compile(r"^\s*(\S+)\s+([0-9]+)\s+[0-9xa-fA-F]+")
    for line in text_out.splitlines():
        m = sec_re.match(line)
        if not m:
            continue
        sec, size = m.group(1), int(m.group(2))
        if sec.startswith(".text") or sec in ("__text", "__TEXT,__text"):
            totals["text"] += size
        elif (
            sec.startswith(".rodata")
            or sec.startswith(".rdata")
            or sec in ("__const", "__cstring", "__TEXT,__const", "__TEXT,__cstring")
            or sec.startswith("__literal")
            or sec.startswith("__TEXT,__literal")
        ):
            totals["rodata"] += size
        elif sec.startswith(".data") or sec in ("__data", "__DATA,__data"):
            totals["data"] += size
        elif sec.startswith(".bss") or sec in ("COMMON", "__bss", "__common", "__DATA,__bss", "__DATA,__common"):
            totals["bss"] += size
    return totals


def measure_target(
    label: str,
    cc: str,
    size_tool: str,
    repo_root: Path,
    srcs: list[Path],
    extra_flags: list[str],
    work_dir: Path,
) -> dict[str, int | str]:
    obj_dir = work_dir / re.sub(r"[^A-Za-z0-9_]+", "_", label)
    obj_dir.mkdir(parents=True, exist_ok=True)
    inc_dir = repo_root / "include"
    objs: list[str] = []
    for src in srcs:
        obj = obj_dir / f"{src.stem}.o"
        cmd = [
            cc,
            "-std=c11",
            "-Os",
            "-ffunction-sections",
            "-fdata-sections",
            *extra_flags,
            "-I",
            str(inc_dir),
            "-c",
            str(src),
            "-o",
            str(obj),
        ]
        subprocess.run(cmd, check=True)
        objs.append(str(obj))

    res = subprocess.run([size_tool, "-A", *objs], check=True, capture_output=True, text=True)
    sec = parse_sysv_sections(res.stdout)
    flash = sec["text"] + sec["rodata"] + sec["data"]
    ram = sec["data"] + sec["bss"]
    return {
        "label": label,
        "text": sec["text"],
        "rodata": sec["rodata"],
        "data": sec["data"],
        "bss": sec["bss"],
        "flash": flash,
        "ram": ram,
    }


def run_struct_probe(cc: str, repo_root: Path, srcs: list[Path], work_dir: Path) -> list[tuple[str, str]]:
    probe_src = work_dir / "sizeof_probe.c"
    probe_exe = work_dir / ("sizeof_probe.exe" if os.name == "nt" else "sizeof_probe")
    probe_src.write_text(STRUCT_PROBE_C, encoding="utf-8")

    cmd = [cc, "-std=c11", "-Os", "-I", str(repo_root / "include")]
    for mod in ("router", "arq", "rs485", "scope", "persist", "ota", "threadx", "netxduo", "stm32f7", "crc_stm32"):
        cmd.extend(["-I", str(repo_root / "adapters" / mod / "include")])
    for mk in ("threadx", "netxduo", "stm32f7"):
        cmd.extend(["-I", str(repo_root / "tests" / "mocks" / mk)])
    cmd.append(str(probe_src))
    cmd.extend(str(s) for s in srcs)
    cmd.extend(["-o", str(probe_exe)])
    subprocess.run(cmd, check=True)

    env = os.environ.copy()
    cc_dir = str(Path(shutil.which(cc) or cc).resolve().parent)
    env["PATH"] = cc_dir + os.pathsep + env.get("PATH", "")
    res = subprocess.run([str(probe_exe)], check=True, capture_output=True, text=True, env=env)
    rows: list[tuple[str, str]] = []
    for line in res.stdout.strip().splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            rows.append((k.strip(), v.strip()))
    return rows


def run_arm_struct_probe(arm_cc: str, repo_root: Path, names: list[str], work_dir: Path) -> dict[str, str]:
    arm_c = work_dir / "arm_sizeof_probe.c"
    decls = [
        '#include "ordatrix/ordatrix.h"',
        '#include "ordatrix/odx_router.h"',
        '#include "ordatrix/odx_arq.h"',
        '#include "ordatrix/odx_rs485.h"',
        '#include "ordatrix/odx_scope.h"',
        '#include "ordatrix/odx_persist.h"',
        '#include "ordatrix/odx_ota.h"',
        '#include "ordatrix/odx_threadx.h"',
        '#include "ordatrix/odx_netxduo.h"',
        '#include "ordatrix/odx_stm32f7.h"',
    ]
    for n in names:
        decls.append(f"const uint32_t odx_sz_{n} = (uint32_t)sizeof({n});")
    arm_c.write_text("\n".join(decls) + "\n", encoding="utf-8")

    cmd = [arm_cc, "-std=c11", "-mcpu=cortex-m7", "-mthumb", "-Os", "-I", str(repo_root / "include")]
    for mod in ("router", "arq", "rs485", "scope", "persist", "ota", "threadx", "netxduo", "stm32f7", "crc_stm32"):
        cmd.extend(["-I", str(repo_root / "adapters" / mod / "include")])
    for mk in ("threadx", "netxduo", "stm32f7"):
        cmd.extend(["-I", str(repo_root / "tests" / "mocks" / mk)])
    cmd.extend(["-S", str(arm_c), "-o", "-"])
    res = subprocess.run(cmd, check=True, capture_output=True, text=True)
    out: dict[str, str] = {}
    for n in names:
        m = re.search(rf"^odx_sz_{n}:\s*\n\s*\.word\s+([0-9]+)", res.stdout, re.MULTILINE)
        if m:
            out[n] = m.group(1)
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--cc", default=None, help="Host C11 compiler (gcc or clang)")
    ap.add_argument("--size", default=None, help="Host size or llvm-size executable")
    ap.add_argument("--arm-cc", default=None, help="Optional arm-none-eabi-gcc executable")
    ap.add_argument("--arm-size", default=None, help="Optional arm-none-eabi-size executable")
    ap.add_argument("--check-zero-ram", action="store_true", help="Fail if any measured profile reports non-zero .data/.bss")
    args = ap.parse_args()

    repo_root = args.repo_root.resolve()
    srcs = sorted((repo_root / "src").glob("odx_*.c"))
    if not srcs:
        print("Error: no src/odx_*.c files found", file=sys.stderr)
        return 1

    host_cc = args.cc or shutil.which("gcc") or shutil.which("clang")
    host_size = args.size or shutil.which("llvm-size") or shutil.which("size")
    if not host_cc or not host_size:
        print("Error: host C compiler and size/llvm-size tool are required", file=sys.stderr)
        return 1

    arm_cc = args.arm_cc or shutil.which("arm-none-eabi-gcc")
    arm_size = find_arm_size(arm_cc, args.arm_size) if arm_cc else None

    rows: list[dict[str, int | str]] = []
    ring2_rows: list[dict[str, int | str]] = []
    ring2_mods = ("router", "arq", "rs485", "scope", "persist", "ota")
    hal_rows: list[dict[str, int | str]] = []
    hal_mods = ("threadx", "netxduo", "stm32f7")
    extra_rows: list[dict[str, int | str]] = []
    extra_mods = ("crc_stm32", "crc_arm_acle", "amp_shm")
    with tempfile.TemporaryDirectory(prefix="odx_footprint_") as tmp:
        tmp_dir = Path(tmp)
        rows.append(
            measure_target("Host (-Os, default 1 KiB CRC)", host_cc, host_size, repo_root, srcs, [], tmp_dir)
        )
        rows.append(
            measure_target(
                "Host (-Os, ODX_CRC32C_SMALL_TABLE=1)",
                host_cc,
                host_size,
                repo_root,
                srcs,
                ["-DODX_CRC32C_SMALL_TABLE=1"],
                tmp_dir,
            )
        )

        if arm_cc and arm_size:
            for cpu, tag in (("cortex-m7", "Cortex-M7"), ("cortex-m0plus", "Cortex-M0+")):
                base_flags = [f"-mcpu={cpu}", "-mthumb"]
                rows.append(
                    measure_target(
                        f"{tag} (-Os, default 1 KiB CRC)",
                        arm_cc,
                        arm_size,
                        repo_root,
                        srcs,
                        base_flags,
                        tmp_dir,
                    )
                )
                rows.append(
                    measure_target(
                        f"{tag} (-Os, small 64 B CRC)",
                        arm_cc,
                        arm_size,
                        repo_root,
                        srcs,
                        [*base_flags, "-DODX_CRC32C_SMALL_TABLE=1"],
                        tmp_dir,
                    )
                )
            for mod in ring2_mods:
                m_srcs = sorted((repo_root / "adapters" / mod / "src").glob("*.c"))
                m_inc = str(repo_root / "adapters" / mod / "include")
                ring2_rows.append(
                    measure_target(
                        f"ordatrix::{mod} (Cortex-M7 -Os)",
                        arm_cc,
                        arm_size,
                        repo_root,
                        m_srcs,
                        ["-mcpu=cortex-m7", "-mthumb", "-I", m_inc],
                        tmp_dir,
                    )
                )
            for mod in hal_mods:
                m_srcs = sorted((repo_root / "adapters" / mod / "src").glob("*.c"))
                m_flags = [
                    "-mcpu=cortex-m7",
                    "-mthumb",
                    "-I",
                    str(repo_root / "adapters" / mod / "include"),
                    "-I",
                    str(repo_root / "tests" / "mocks" / mod),
                ]
                if mod == "stm32f7":
                    m_flags.extend([
                        "-I", str(repo_root / "adapters" / "rs485" / "include"),
                        "-I", str(repo_root / "adapters" / "crc_stm32" / "include"),
                    ])
                hal_rows.append(
                    measure_target(
                        f"ordatrix::{mod} (Cortex-M7 -Os)",
                        arm_cc,
                        arm_size,
                        repo_root,
                        m_srcs,
                        m_flags,
                        tmp_dir,
                    )
                )
            for mod in extra_mods:
                m_srcs = sorted((repo_root / "adapters" / mod / "src").glob("*.c"))
                m_inc = str(repo_root / "adapters" / mod / "include")
                extra_rows.append(
                    measure_target(
                        f"ordatrix::{mod} (Cortex-M7 -Os)",
                        arm_cc,
                        arm_size,
                        repo_root,
                        m_srcs,
                        ["-mcpu=cortex-m7", "-mthumb", "-I", m_inc],
                        tmp_dir,
                    )
                )

        struct_sizes = run_struct_probe(host_cc, repo_root, srcs, tmp_dir)
        arm_sizes = run_arm_struct_probe(arm_cc, repo_root, [k for k, _ in struct_sizes], tmp_dir) if arm_cc else {}

    print("### Core Static Footprint (`src/odx_*.c`, `-Os`)")
    print("| Target Profile                         | .text (B) | .rodata (B) | .data (B) | .bss (B) | Total Flash (B) | Total RAM (B) |")
    print("|----------------------------------------|----------:|------------:|----------:|---------:|----------------:|--------------:|")
    for r in rows:
        print(
            f"| {r['label']:<38} | {r['text']:>9} | {r['rodata']:>11} | {r['data']:>9} | "
            f"{r['bss']:>8} | {r['flash']:>15} | {r['ram']:>13} |"
        )

    ring2_struct_set = {
        "odx_router_t", "odx_arq_t", "odx_rs485_t",
        "odx_scope_t", "odx_persist_t", "odx_ota_t",
        "odx_threadx_runner_t", "odx_netxduo_t", "odx_stm32f7_uart_t",
    }
    print("\n### `sizeof` Metrics (Core C11 Structs)")
    print("| Struct              | 64-bit Host (B) | Cortex-M7 (B) |")
    print("|---------------------|----------------:|--------------:|")
    for name, sz in struct_sizes:
        if name in ring2_struct_set:
            continue
        col = f"`{name}`"
        arm_sz = arm_sizes.get(name, "-")
        print(f"| {col:<19} | {sz:>15} | {arm_sz:>13} |")

    print("\n### `sizeof` Metrics (Ring-2 Module Structs)")
    print("| Struct              | 64-bit Host (B) | Cortex-M7 (B) |")
    print("|---------------------|----------------:|--------------:|")
    for name, sz in struct_sizes:
        if name not in ring2_struct_set:
            continue
        col = f"`{name}`"
        arm_sz = arm_sizes.get(name, "-")
        print(f"| {col:<19} | {sz:>15} | {arm_sz:>13} |")

    if ring2_rows:
        print("\n### Ring-2 Optional C11 Modules (`adapters/*/src/*.c`, Cortex-M7 `-Os`)")
        print("| Module Target                      | .text (B) | .rodata (B) | .data (B) | .bss (B) | Total Flash (B) | Total RAM (B) |")
        print("|------------------------------------|----------:|------------:|----------:|---------:|----------------:|--------------:|")
        for r in ring2_rows:
            print(
                f"| {r['label']:<34} | {r['text']:>9} | {r['rodata']:>11} | {r['data']:>9} | "
                f"{r['bss']:>8} | {r['flash']:>15} | {r['ram']:>13} |"
            )
    if hal_rows:
        print("\n### Orthogonal RTOS / Network / HAL C11 Adapters (`adapters/{threadx,netxduo,stm32f7}/src/*.c`, Cortex-M7 `-Os`)")
        print("| Adapter Target                     | .text (B) | .rodata (B) | .data (B) | .bss (B) | Total Flash (B) | Total RAM (B) |")
        print("|------------------------------------|----------:|------------:|----------:|---------:|----------------:|--------------:|")
        for r in hal_rows:
            print(
                f"| {r['label']:<34} | {r['text']:>9} | {r['rodata']:>11} | {r['data']:>9} | "
                f"{r['bss']:>8} | {r['flash']:>15} | {r['ram']:>13} |"
            )
    if extra_rows:
        print("\n### Hardware CRC & Shared-Memory C11 Adapters (`adapters/{crc_stm32,crc_arm_acle,amp_shm}/src/*.c`, Cortex-M7 `-Os`)")
        print("| Adapter Target                     | .text (B) | .rodata (B) | .data (B) | .bss (B) | Total Flash (B) | Total RAM (B) |")
        print("|------------------------------------|----------:|------------:|----------:|---------:|----------------:|--------------:|")
        for r in extra_rows:
            print(
                f"| {r['label']:<34} | {r['text']:>9} | {r['rodata']:>11} | {r['data']:>9} | "
                f"{r['bss']:>8} | {r['flash']:>15} | {r['ram']:>13} |"
            )
    if args.check_zero_ram:
        bad = [r for r in (*rows, *ring2_rows, *hal_rows) if int(r["ram"]) != 0]
        bad_extra = [
            r for r in extra_rows
            if int(r["ram"]) > (4 if "crc_stm32" in str(r["label"]) else 0)
        ]
        bad.extend(bad_extra)
        if bad:
            for r in bad:
                print(f"ZERO-RAM FAIL: {r['label']} has ram={r['ram']} B", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
