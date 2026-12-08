# SPDX-License-Identifier: Apache-2.0
"""Clean-room repository gate for Ordatrix (libordatrix)."""

from __future__ import annotations

import hashlib
import os
import re
import subprocess
import sys

EXPECTED_LICENSE_SHA256 = "cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30"
MAX_FILE_LINES = 500
SPDX_TOKEN = "SPDX-License-Identifier: Apache-2.0"

FORBIDDEN_ARTIFACT_EXTS = (
    ".profraw",
    ".profdata",
    ".gcda",
    ".gcno",
    ".o",
    ".obj",
    ".exe",
    ".a",
    ".lib",
)

ALLOWED_URL_HOSTS = frozenset({
    "github.com",
    "www.apache.org",
    "apache.org",
    "spdx.org",
    "img.shields.io",
    "www.rfc-editor.org",
    "datatracker.ietf.org",
    "www.wireshark.org",
    "wireshark.org",
    "cmake.org",
    "semver.org",
    "keepachangelog.com",
    "www.contributor-covenant.org",
    "contributor-covenant.org",
    "citation-file-format.github.io",
    "orcid.org",
    "sonarcloud.io",
})

RING2_DIRS = (
    "adapters/router/",
    "adapters/arq/",
    "adapters/rs485/",
    "adapters/scope/",
    "adapters/persist/",
    "adapters/ota/",
)

CORE_WORD_RE = re.compile(
    r"\b(udp|tcp|stm32|cortex|arm|imx|lwip|freertos|zephyr|vxworks|"
    r"cmsis|winsock|win32|malloc|calloc|realloc|free)\b",
    re.IGNORECASE,
)
HEAP_CALL_RE = re.compile(r"\b(?:malloc|calloc|realloc|free|alloca)\s*\(")
CORE_HDR_RE = re.compile(
    r"<(?:windows|sys/socket|unistd|pthread|arm_acle)\.h>",
    re.IGNORECASE,
)
C_COMMENT_OR_STR_RE = re.compile(
    r"//[^\n]*|/\*.*?\*/|\"(?:\\.|[^\"\\\n])*\"",
    re.DOTALL,
)
C_COMMENT_ONLY_RE = re.compile(r"//[^\n]*|/\*.*?\*/", re.DOTALL)
NET_WORD_RE = re.compile(r"\b(udp|tcp)\b", re.IGNORECASE)
STM32F7_FORBIDDEN_RE = re.compile(r"\b(?:LL_[A-Za-z0-9_]+|stm32f7xx_ll_|lwip)\b", re.IGNORECASE)
THREADX_CROSS_RE = re.compile(r"(?:stm32|cortex|\blwip\b|\bnx_[A-Za-z0-9_]*)", re.IGNORECASE)
NETXDUO_CROSS_RE = re.compile(r"(?:stm32|cortex|\blwip\b|odx_threadx|\btx_api\b)", re.IGNORECASE)
STM32F7_CROSS_RE = re.compile(r"\b(?:tx_api|nx_api|odx_threadx|odx_netxduo)\b", re.IGNORECASE)
URL_HOST_RE = re.compile(r"https?://([A-Za-z0-9.-]+)", re.IGNORECASE)
BAD_PATH_RE = re.compile(
    r"(?:stage[_-]?\d+|fixes\d*|bugfix|_reg\d*(?=\.)|_v\d+(?=\.)|test_coverage_|_guards\d+|final|ring\d+|clause)",
    re.IGNORECASE,
)

LEAK_RE = re.compile(
    r"(?:[A-Za-z]:\\Users\\|/Users/[A-Za-z0-9._-]+|/home/[A-Za-z0-9._-]+|"
    r"\b(?:192\.168\.\d{1,3}\.\d{1,3}|10\.\d{1,3}\.\d{1,3}\.\d{1,3}|"
    r"172\.(?:1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3})\b|"
    r"\bghp_[A-Za-z0-9]{10,}|\bgithub_pat_[A-Za-z0-9_]{10,}|"
    r"\bAKIA[0-9A-Z]{16}\b|BEGIN (?:RSA |OPENSSH |EC )?PRIVATE KEY)",
    re.IGNORECASE,
)


def repo_root() -> str:
    return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def discover_files(root: str) -> list[str]:
    try:
        out = subprocess.check_output(
            ["git", "ls-files", "--cached", "--others", "--exclude-standard"],
            cwd=root,
            stderr=subprocess.DEVNULL,
            text=True,
            encoding="utf-8",
        )
        paths = [p.replace("\\", "/") for p in out.splitlines() if p.strip()]
        return sorted(p for p in paths if os.path.isfile(os.path.join(root, p)))
    except (OSError, subprocess.CalledProcessError):
        collected: list[str] = []
        skip_dirs = {".git", "_deps", "__pycache__"}
        for dirpath, dirnames, filenames in os.walk(root):
            dirnames[:] = sorted(
                d for d in dirnames if d not in skip_dirs and not d.startswith("build")
            )
            for fn in sorted(filenames):
                rel = os.path.relpath(os.path.join(dirpath, fn), root).replace("\\", "/")
                if not rel.startswith("test-results/"):
                    collected.append(rel)
        return collected


def needs_spdx(rel: str) -> bool:
    base = os.path.basename(rel)
    if base in ("CMakeLists.txt", "Doxyfile"):
        return True
    if rel.endswith((".c", ".h", ".cpp", ".hpp", ".ld", ".in")):
        return True
    if rel.startswith("cmake/") and rel.endswith(".cmake"):
        return True
    if rel.startswith("tools/") and rel.endswith(".lua"):
        return True
    if rel.startswith("scripts/") and rel.endswith(".py"):
        return True
    if rel.startswith(".github/") and rel.endswith(".yml"):
        return True
    if rel in (".devcontainer/Dockerfile", ".pre-commit-config.yaml"):
        return True
    return False


def is_net_isolated_file(rel: str) -> bool:
    if rel in ("docs/wire_spec.md", "examples/loopback_demo.c"):
        return True
    if rel.startswith(("fuzz/", "benchmarks/")):
        return True
    if rel.startswith("tests/"):
        base = os.path.basename(rel)
        if base.startswith(("test_socket_", "test_netxduo")) or base == "test_stm32h7_showcase_mock.c":
            return False
        if rel.startswith(("tests/mocks/stm32h7/", "tests/mocks/netxduo/")):
            return False
        return True
    return False


def check_license_notice_version(root: str, errors: list[str]) -> None:
    lic_path = os.path.join(root, "LICENSE")
    if not os.path.isfile(lic_path):
        errors.append("LICENSE: missing file")
    else:
        with open(lic_path, "rb") as fh:
            digest = hashlib.sha256(fh.read()).hexdigest()
        if digest != EXPECTED_LICENSE_SHA256:
            errors.append(f"LICENSE: SHA-256 mismatch ({digest} != {EXPECTED_LICENSE_SHA256})")

    notice_path = os.path.join(root, "NOTICE")
    if not os.path.isfile(notice_path) or os.path.getsize(notice_path) == 0:
        errors.append("NOTICE: missing or empty")

    ver_hdr = os.path.join(root, "include/ordatrix/odx_version.h")
    cmk = os.path.join(root, "CMakeLists.txt")
    dox = os.path.join(root, "Doxyfile")
    versions: dict[str, str] = {}

    if os.path.isfile(ver_hdr):
        txt = open(ver_hdr, "r", encoding="utf-8", errors="replace").read()
        maj = re.search(r"#define\s+ODX_VERSION_MAJOR_NUM\s+(\d+)", txt)
        min_v = re.search(r"#define\s+ODX_VERSION_MINOR_NUM\s+(\d+)", txt)
        pat = re.search(r"#define\s+ODX_VERSION_PATCH_NUM\s+(\d+)", txt)
        if maj and min_v and pat:
            versions["odx_version.h"] = f"{maj.group(1)}.{min_v.group(1)}.{pat.group(1)}"
        else:
            errors.append("include/ordatrix/odx_version.h: failed to parse version macros")

    if os.path.isfile(cmk):
        txt = open(cmk, "r", encoding="utf-8", errors="replace").read()
        m = re.search(r"project\s*\(\s*ordatrix\b.*?\bVERSION\s+(\d+\.\d+\.\d+)", txt, re.DOTALL)
        if m:
            versions["CMakeLists.txt"] = m.group(1)
        else:
            errors.append("CMakeLists.txt: failed to parse project(ordatrix VERSION ...)")

    if os.path.isfile(dox):
        txt = open(dox, "r", encoding="utf-8", errors="replace").read()
        m = re.search(r"^\s*PROJECT_NUMBER\s*=\s*(\d+\.\d+\.\d+)\s*$", txt, re.MULTILINE)
        if m:
            versions["Doxyfile"] = m.group(1)
        else:
            errors.append("Doxyfile: failed to parse PROJECT_NUMBER")

    cit = os.path.join(root, "CITATION.cff")
    if os.path.isfile(cit):
        txt = open(cit, "r", encoding="utf-8", errors="replace").read()
        m = re.search(r'^version:\s*"(\d+\.\d+\.\d+)"\s*$', txt, re.MULTILINE)
        if m:
            versions["CITATION.cff"] = m.group(1)
        else:
            errors.append("CITATION.cff: failed to parse version")

    lua = os.path.join(root, "tools/wireshark_odx.lua")
    if os.path.isfile(lua):
        txt = open(lua, "r", encoding="utf-8", errors="replace").read()
        m = re.search(r"\(v(\d+\.\d+\.\d+)\)", txt)
        if m:
            versions["wireshark_odx.lua"] = m.group(1)
        else:
            errors.append("tools/wireshark_odx.lua: failed to parse version")

    sonar = os.path.join(root, "sonar-project.properties")
    if os.path.isfile(sonar):
        txt = open(sonar, "r", encoding="utf-8", errors="replace").read()
        m = re.search(r"^\s*sonar\.projectVersion\s*=\s*(\d+\.\d+\.\d+)\s*$", txt, re.MULTILINE)
        if m:
            versions["sonar-project.properties"] = m.group(1)
        else:
            errors.append("sonar-project.properties: failed to parse sonar.projectVersion")

    bug = os.path.join(root, ".github/ISSUE_TEMPLATE/bug_report.yml")
    if os.path.isfile(bug):
        txt = open(bug, "r", encoding="utf-8", errors="replace").read()
        m = re.search(r"`(\d+\.\d+\.\d+)`", txt)
        if m:
            versions["bug_report.yml"] = m.group(1)
        else:
            errors.append(".github/ISSUE_TEMPLATE/bug_report.yml: failed to parse version")

    if len(set(versions.values())) != 1 or len(versions) != 7:
        errors.append(f"version-sync: mismatch {versions}")


def strip_c_comments_and_strings(text: str) -> str:
    def _blank(match: re.Match[str]) -> str:
        return "".join("\n" if ch == "\n" else " " for ch in match.group(0))

    return C_COMMENT_OR_STR_RE.sub(_blank, text)


def strip_c_comments(text: str) -> str:
    def _blank(match: re.Match[str]) -> str:
        return "".join("\n" if ch == "\n" else " " for ch in match.group(0))

    return C_COMMENT_ONLY_RE.sub(_blank, text)


def check_file(root: str, rel: str, errors: list[str]) -> None:
    if rel.endswith(FORBIDDEN_ARTIFACT_EXTS) or rel.startswith("test-results/"):
        errors.append(f"{rel}:1: forbidden build or coverage artifact in repository")
        return
    top = rel.split("/", 1)[0]
    if top.startswith("build"):
        errors.append(f"{rel}:1: forbidden build directory artifact in repository")
        return
    if BAD_PATH_RE.search(os.path.basename(rel)):
        errors.append(
            f"{rel}:1: milestone/batch/coverage filename token is forbidden; use subsystem/domain naming"
        )

    full = os.path.join(root, rel)
    with open(full, "rb") as fh:
        raw = fh.read()
    if b"\x00" in raw:
        return

    if b"\r" in raw:
        errors.append(f"{rel}:1: CRLF or CR byte found (must be LF only)")

    text = raw.decode("utf-8", errors="replace")
    lines = text.splitlines()
    if len(lines) > MAX_FILE_LINES:
        errors.append(f"{rel}:{MAX_FILE_LINES + 1}: exceeds {MAX_FILE_LINES} lines ({len(lines)})")

    if needs_spdx(rel):
        first = lines[0] if lines else ""
        if SPDX_TOKEN not in first:
            errors.append(f"{rel}:1: missing '{SPDX_TOKEN}' on line 1")

    is_c_src = rel.endswith((".c", ".h", ".cpp", ".hpp"))
    in_core = rel.startswith(("include/ordatrix/", "src/"))
    in_ring2 = rel.startswith(RING2_DIRS)
    in_threadx = rel.startswith("adapters/threadx/")
    in_netxduo = rel.startswith("adapters/netxduo/")
    in_stm32f7 = rel.startswith("adapters/stm32f7/")
    in_ortho = in_threadx or in_netxduo or in_stm32f7
    in_net_iso = is_net_isolated_file(rel)
    stripped_lines = strip_c_comments_and_strings(text).splitlines() if (in_ring2 or in_ortho) else []
    c_stripped_lines = strip_c_comments(text).splitlines() if in_ortho else []

    for idx, line in enumerate(lines, 1):
        if is_c_src and any(ord(ch) > 0x7F for ch in line):
            errors.append(f"{rel}:{idx}: non-ASCII character in C/C++ source/header")
        if in_core:
            m = CORE_WORD_RE.search(line)
            if m:
                errors.append(f"{rel}:{idx}: core isolation violation token '{m.group(0)}'")
            mh = CORE_HDR_RE.search(line)
            if mh:
                errors.append(f"{rel}:{idx}: forbidden header '{mh.group(0)}' in core")
        elif in_ring2:
            mh = CORE_HDR_RE.search(line)
            if mh:
                errors.append(f"{rel}:{idx}: forbidden OS/platform header '{mh.group(0)}' in Ring-2 module")
            sline = stripped_lines[idx - 1] if (idx - 1) < len(stripped_lines) else ""
            mheap = HEAP_CALL_RE.search(sline)
            if mheap:
                errors.append(f"{rel}:{idx}: forbidden heap allocation '{mheap.group(0).strip()}' in Ring-2 module")
        elif in_net_iso:
            mn = NET_WORD_RE.search(line)
            if mn:
                errors.append(f"{rel}:{idx}: transport token '{mn.group(0)}' in isolated target")

        if in_ortho:
            sline = stripped_lines[idx - 1] if (idx - 1) < len(stripped_lines) else ""
            mheap = HEAP_CALL_RE.search(sline)
            if mheap:
                errors.append(f"{rel}:{idx}: forbidden heap allocation '{mheap.group(0).strip()}' in adapter")
            csline = c_stripped_lines[idx - 1] if (idx - 1) < len(c_stripped_lines) else ""
            if in_threadx:
                m_tx = THREADX_CROSS_RE.search(csline)
                if m_tx:
                    errors.append(f"{rel}:{idx}: cross-adapter token '{m_tx.group(0)}' in adapters/threadx")
            elif in_netxduo:
                m_nx = NETXDUO_CROSS_RE.search(csline)
                if m_nx:
                    errors.append(f"{rel}:{idx}: cross-adapter token '{m_nx.group(0)}' in adapters/netxduo")
            elif in_stm32f7:
                m_f7 = STM32F7_CROSS_RE.search(csline)
                if m_f7:
                    errors.append(f"{rel}:{idx}: cross-adapter token '{m_f7.group(0)}' in adapters/stm32f7")

        if in_stm32f7:
            mf7 = STM32F7_FORBIDDEN_RE.search(line)
            if mf7:
                errors.append(f"{rel}:{idx}: forbidden LL/LwIP token '{mf7.group(0)}' in adapters/stm32f7")

        for mu in URL_HOST_RE.finditer(line):
            host = mu.group(1).lower()
            if host not in ALLOWED_URL_HOSTS:
                errors.append(f"{rel}:{idx}: non-allowlisted URL host '{mu.group(1)}'")

        ml = LEAK_RE.search(line)
        if ml:
            errors.append(f"{rel}:{idx}: leak/secret/host-path pattern matched '{ml.group(0)}'")


def main() -> int:
    root = repo_root()
    files = discover_files(root)
    errors: list[str] = []
    check_license_notice_version(root, errors)
    for rel in files:
        check_file(root, rel, errors)

    if errors:
        for err in errors:
            sys.stderr.write(f"CLEAN-ROOM FAIL: {err}\n")
        sys.stderr.write(
            f"Clean-room gate failed with {len(errors)} violation(s) across {len(files)} files.\n"
        )
        return 1

    print(f"Clean-room gate PASS: checked {len(files)} files, 0 violations.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
