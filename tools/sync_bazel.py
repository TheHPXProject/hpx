#!/usr/bin/env python3
# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""Sync (or drift-check) Bazel metadata files from HPX's CMake sources.

Regenerates:
  - bazel/core_modules.bzl     (from libs/core/*/CMakeLists.txt)
  - bazel/full_modules.bzl     (from libs/full/*/CMakeLists.txt)
  - bazel/standard_headers.bzl (from cmake/standard_headers.inc)

Usage:
  python3 tools/sync_bazel.py          # update files in place
  python3 tools/sync_bazel.py --check  # exit non-zero if out of sync
"""

from __future__ import annotations

import argparse
import difflib
import re
import sys
from pathlib import Path

# Core modules requiring optional external SDKs (GPU/MPI/GASNet/LCI/LCW/
# OpenSHMEM/Likwid/Thrust/Tracy) that are excluded from the default Bazel build.
OPTIONAL_SDK_MODULES = {
    "async_cuda",
    "async_mpi",
    "async_sycl",
    "gasnet_base",
    "lci_base",
    "lcw_base",
    "likwid",
    "mpi_base",
    "openshmem_base",
    "thrust",
    "tracy",
}

# Full modules requiring optional networking/device SDKs (NCCL/UCX/GASNet/LCI/
# LCW/MPI/OpenSHMEM) that are excluded from the default Bazel build.
OPTIONAL_FULL_SDK_MODULES = {
    "device_conduit_nccl",
    "device_conduit_ucx",
    "parcelport_gasnet",
    "parcelport_lci",
    "parcelport_lcw",
    "parcelport_mpi",
    "parcelport_openshmem",
}

# Headers gated behind experimental language features (e.g. C++26 reflection)
# not enabled in the default Bazel build.
EXTRA_FULL_EXCLUDES = {
    "runtime_components": [
        "hpx/runtime_components/reflect_client.hpp",
        "hpx/runtime_components/reflect_client_macros.hpp",
    ],
}

_ADD_MODULE_KEYWORDS = [
    "CUDA",
    "CONFIG_FILES",
    "NO_CONFIG_IN_GENERATED_HEADERS",
    "GLOBAL_HEADER_GEN",
    "GLOBAL_HEADER_MODULE_GEN",
    "SOURCES",
    "HEADERS",
    "MACRO_HEADERS",
    "COMPAT_HEADERS",
    "GENERATED_HEADERS",
    "OBJECTS",
    "DEPENDENCIES",
    "PRIVATE_DEPENDENCIES",
    "INCLUDE_DIRECTORIES",
    "MODULE_DEPENDENCIES",
    "THIRD_PARTY_HEADERS",
    "CMAKE_SUBDIRS",
    "EXCLUDE_FROM_GLOBAL_HEADER",
    "ADD_TO_GLOBAL_HEADER",
]

_LICENSE_HEADER = """\
# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
"""


def _strip_cmake_comments(text: str) -> str:
    return "\n".join(line.split("#", 1)[0] for line in text.splitlines())


def _clean_cmake_token(token: str) -> str:
    token = token.strip()
    if len(token) >= 2 and token[0] == '"' and token[-1] == '"':
        token = token[1:-1]
    return token


def _extract_cmake_list(
    text: str, var_name: str, _seen: set[str] | None = None
) -> list[str]:
    if _seen is None:
        _seen = set()
    if var_name in _seen:
        return []
    _seen = _seen | {var_name}
    out: list[str] = []
    for m in re.finditer(rf"\bset\(\s*{re.escape(var_name)}\b(.*?)\)", text, re.DOTALL):
        body = _strip_cmake_comments(m.group(1))
        for tok in body.split():
            if tok.startswith("${"):
                ref_m = re.match(r"^\$\{([A-Za-z0-9_]+)\}$", tok)
                if ref_m and ref_m.group(1) != var_name:
                    out.extend(_extract_cmake_list(text, ref_m.group(1), _seen))
                continue
            out.append(_clean_cmake_token(tok))
    return out


def _extract_add_module_arg(text: str, arg_name: str) -> list[str]:
    m = re.search(r"\badd_hpx_module\((.*)\)", text, re.DOTALL)
    if not m:
        return []
    call = m.group(1)
    kw_pat = "|".join(_ADD_MODULE_KEYWORDS)
    am = re.search(
        rf"\b{re.escape(arg_name)}\b(.*?)(?=\b(?:{kw_pat})\b|\Z)",
        call,
        re.DOTALL,
    )
    if not am:
        return []
    body = _strip_cmake_comments(am.group(1))
    out: list[str] = []
    for tok in body.split():
        if tok.startswith("${"):
            ref_m = re.match(r"^\$\{([A-Za-z0-9_]+)\}$", tok)
            if ref_m:
                out.extend(_extract_cmake_list(text, ref_m.group(1)))
            continue
        out.append(_clean_cmake_token(tok))
    return out


def _is_detail_header(path: str) -> bool:
    return "/detail/" in path or path.startswith("detail/")


def _compress_exclusions(excl: list[str], all_non_detail: set[str]) -> list[str]:
    """Collapse a directory's excluded headers into 'dir/' when all non-detail
    headers under that directory are excluded (and there are >= 3 of them)."""
    excl_set = set(excl)
    # Candidate top-level subdirs (e.g. hpx/<mod>/<subdir>/)
    by_dir: dict[str, set[str]] = {}
    for h in all_non_detail:
        parts = h.split("/")
        if len(parts) >= 4:
            prefix = "/".join(parts[:3]) + "/"
            by_dir.setdefault(prefix, set()).add(h)

    collapsed_prefixes: list[str] = []
    covered: set[str] = set()
    for prefix, files in sorted(by_dir.items()):
        if len(files) >= 3 and files.issubset(excl_set):
            collapsed_prefixes.append(prefix)
            covered |= files

    remaining = sorted(excl_set - covered)
    return sorted(collapsed_prefixes + remaining)


def _format_str_list(name: str, items: list[str]) -> str:
    lines = [f"{name} = ["]
    for item in items:
        lines.append(f'    "{item}",')
    lines.append("]")
    return "\n".join(lines)


def _format_str_list_dict(name: str, mapping: dict[str, list[str]]) -> str:
    lines = [f"{name} = {{"]
    for key in sorted(mapping):
        vals = mapping[key]
        if len(vals) == 1 and len(key) + len(vals[0]) < 62:
            lines.append(f'    "{key}": ["{vals[0]}"],')
        else:
            lines.append(f'    "{key}": [')
            for v in vals:
                lines.append(f'        "{v}",')
            lines.append("    ],")
    lines.append("}")
    return "\n".join(lines)


def _generate_core_modules_bzl(root: Path) -> str:
    core_dir = root / "libs/core"
    modules = sorted(
        d.name
        for d in core_dir.iterdir()
        if d.is_dir()
        and (d / "CMakeLists.txt").is_file()
        and d.name not in OPTIONAL_SDK_MODULES
    )

    no_global_header: list[str] = []
    no_cxx_module: list[str] = []
    no_config_header: list[str] = []
    extra_macro_headers: dict[str, list[str]] = {}
    exclude_map: dict[str, list[str]] = {}
    add_map: dict[str, list[str]] = {}

    for m in modules:
        txt = (core_dir / m / "CMakeLists.txt").read_text(encoding="utf-8", errors="replace")
        inc_base = core_dir / m / "include"

        gen_hdr = not re.search(r"GLOBAL_HEADER_GEN\s+OFF", txt)
        gen_mod = bool(re.search(r"GLOBAL_HEADER_MODULE_GEN\s+ON", txt))
        no_cfg = "NO_CONFIG_IN_GENERATED_HEADERS" in txt

        if not gen_hdr:
            no_global_header.append(m)
        if not gen_mod:
            no_cxx_module.append(m)
        if no_cfg:
            no_config_header.append(m)

        if not gen_hdr:
            continue

        all_non_detail = {
            p.relative_to(inc_base).as_posix()
            for p in inc_base.rglob("*")
            if p.is_file()
            and p.suffix in (".hpp", ".h")
            and not _is_detail_header(p.relative_to(inc_base).as_posix())
        }

        raw_excl = _extract_add_module_arg(txt, "EXCLUDE_FROM_GLOBAL_HEADER")
        excl = sorted(
            {
                h
                for h in raw_excl
                if (inc_base / h).is_file() and not _is_detail_header(h)
            }
        )
        if excl:
            exclude_map[m] = _compress_exclusions(excl, all_non_detail)

        excl_set = set(raw_excl)
        add: list[str] = []
        seen_add: set[str] = set()
        for h in _extract_add_module_arg(txt, "ADD_TO_GLOBAL_HEADER"):
            if (
                h not in excl_set
                and h not in seen_add
                and (inc_base / h).is_file()
                and _is_detail_header(h)
            ):
                seen_add.add(h)
                add.append(h)
        if add:
            add_map[m] = add

        if gen_mod:
            default_macro = f"hpx/{m}/macros.hpp"
            extras = [
                h
                for h in _extract_add_module_arg(txt, "MACRO_HEADERS")
                if (inc_base / h).is_file() and h != default_macro
            ]
            if extras:
                extra_macro_headers[m] = sorted(set(extras))

    inc_local_dir = core_dir / "include_local/include"
    include_local_generated = sorted(
        p.relative_to(inc_local_dir).as_posix()[: -len(".in")]
        for p in inc_local_dir.rglob("*.in")
        if p.is_file()
    )

    sections = [
        _LICENSE_HEADER.rstrip(),
        "",
        '"""Declarative metadata for HPX core modules in the Bazel build.',
        "",
        "Generated by tools/sync_bazel.py from libs/core/*/CMakeLists.txt.",
        '"""',
        "",
        "# Unconditionally enabled core modules (excludes GPU/MPI/GASNet/LCI/LCW/",
        "# OpenSHMEM/Likwid/Thrust/Tracy modules that require optional external SDKs).",
        _format_str_list("CORE_MODULES", modules),
        "",
        'CORE_MODULE_INCLUDES = ["libs/core/" + m + "/include" for m in CORE_MODULES]',
        "",
        "# Modules with GLOBAL_HEADER_GEN OFF (no hpx/modules/<mod>.hpp generated).",
        _format_str_list("NO_GLOBAL_HEADER", no_global_header),
        "",
        "# Modules excluded from HPX.Core C++20 module purview (GLOBAL_HEADER_MODULE_GEN OFF).",
        _format_str_list("NO_CXX_MODULE", no_cxx_module),
        "",
        "# Modules with NO_CONFIG_IN_GENERATED_HEADERS.",
        _format_str_list("NO_CONFIG_HEADER", no_config_header),
        "",
        "# Macro headers beyond the conventional `hpx/<mod>/macros.hpp`.",
        _format_str_list_dict("EXTRA_MACRO_HEADERS", extra_macro_headers),
        "",
        "# Non-detail headers excluded from `hpx/modules/<mod>.hpp`. Entries ending in",
        '# "/" exclude all headers under that directory prefix.',
        _format_str_list_dict("EXCLUDE_FROM_GLOBAL_HEADER", exclude_map),
        "",
        "# Detail headers explicitly added to `hpx/modules/<mod>.hpp`.",
        _format_str_list_dict("ADD_TO_GLOBAL_HEADER", add_map),
        "",
        "# Top-level headers in libs/core/include_local generated from `hpx/<name>.hpp.in`",
        "# in local-only builds (when distributed runtime is disabled).",
        _format_str_list("INCLUDE_LOCAL_GENERATED_HEADERS", include_local_generated),
        "",
    ]
    return "\n".join(sections)


def _generate_full_modules_bzl(root: Path) -> str:
    full_dir = root / "libs/full"
    modules = sorted(
        d.name
        for d in full_dir.iterdir()
        if d.is_dir()
        and (d / "CMakeLists.txt").is_file()
        and d.name not in OPTIONAL_FULL_SDK_MODULES
    )

    no_global_header: list[str] = []
    no_cxx_module: list[str] = []
    no_config_header: list[str] = []
    extra_macro_headers: dict[str, list[str]] = {}
    exclude_map: dict[str, list[str]] = {}
    add_map: dict[str, list[str]] = {}

    for m in modules:
        txt = (full_dir / m / "CMakeLists.txt").read_text(encoding="utf-8", errors="replace")
        inc_base = full_dir / m / "include"

        gen_hdr = not re.search(r"GLOBAL_HEADER_GEN\s+OFF", txt)
        gen_mod = bool(re.search(r"GLOBAL_HEADER_MODULE_GEN\s+ON", txt))
        no_cfg = "NO_CONFIG_IN_GENERATED_HEADERS" in txt

        if not gen_hdr:
            no_global_header.append(m)
        if not gen_mod:
            no_cxx_module.append(m)
        if no_cfg:
            no_config_header.append(m)

        if not gen_hdr or not inc_base.is_dir():
            continue

        all_non_detail = {
            p.relative_to(inc_base).as_posix()
            for p in inc_base.rglob("*")
            if p.is_file()
            and p.suffix in (".hpp", ".h")
            and not _is_detail_header(p.relative_to(inc_base).as_posix())
        }

        raw_excl = _extract_add_module_arg(txt, "EXCLUDE_FROM_GLOBAL_HEADER") + EXTRA_FULL_EXCLUDES.get(m, [])
        excl = sorted(
            {
                h
                for h in raw_excl
                if (inc_base / h).is_file() and not _is_detail_header(h)
            }
        )
        if excl:
            exclude_map[m] = _compress_exclusions(excl, all_non_detail)

        excl_set = set(raw_excl)
        add: list[str] = []
        seen_add: set[str] = set()
        for h in _extract_add_module_arg(txt, "ADD_TO_GLOBAL_HEADER"):
            if (
                h not in excl_set
                and h not in seen_add
                and (inc_base / h).is_file()
                and _is_detail_header(h)
            ):
                seen_add.add(h)
                add.append(h)
        if add:
            add_map[m] = add

        if gen_mod:
            default_macro = f"hpx/{m}/macros.hpp"
            extras = [
                h
                for h in _extract_add_module_arg(txt, "MACRO_HEADERS")
                if (inc_base / h).is_file() and h != default_macro
            ]
            if extras:
                extra_macro_headers[m] = sorted(set(extras))

    sections = [
        _LICENSE_HEADER.rstrip(),
        "",
        '"""Declarative metadata for HPX full (distributed) modules in the Bazel build.',
        "",
        "Generated by tools/sync_bazel.py from libs/full/*/CMakeLists.txt.",
        '"""',
        "",
        "# Unconditionally enabled full modules for distributed TCP builds (excludes",
        "# NCCL/UCX/GASNet/LCI/LCW/MPI/OpenSHMEM modules requiring optional SDKs).",
        _format_str_list("FULL_MODULES", modules),
        "",
        'FULL_MODULE_INCLUDES = ["libs/full/" + m + "/include" for m in FULL_MODULES]',
        "",
        "# Modules with GLOBAL_HEADER_GEN OFF (no hpx/modules/<mod>.hpp generated).",
        _format_str_list("FULL_NO_GLOBAL_HEADER", no_global_header),
        "",
        "# Modules excluded from HPX.Full C++20 module purview (GLOBAL_HEADER_MODULE_GEN OFF).",
        _format_str_list("FULL_NO_CXX_MODULE", no_cxx_module),
        "",
        "# Modules with NO_CONFIG_IN_GENERATED_HEADERS.",
        _format_str_list("FULL_NO_CONFIG_HEADER", no_config_header),
        "",
        "# Macro headers beyond the conventional `hpx/<mod>/macros.hpp`.",
        _format_str_list_dict("FULL_EXTRA_MACRO_HEADERS", extra_macro_headers),
        "",
        "# Non-detail headers excluded from `hpx/modules/<mod>.hpp`. Entries ending in",
        '# "/" exclude all headers under that directory prefix.',
        _format_str_list_dict("FULL_EXCLUDE_FROM_GLOBAL_HEADER", exclude_map),
        "",
        "# Detail headers explicitly added to `hpx/modules/<mod>.hpp`.",
        _format_str_list_dict("FULL_ADD_TO_GLOBAL_HEADER", add_map),
        "",
    ]
    return "\n".join(sections)


def _generate_standard_headers_bzl(root: Path) -> str:
    raw = (root / "cmake/standard_headers.inc").read_text(encoding="utf-8")
    joined: list[str] = []
    accum = ""
    for line in raw.splitlines():
        if re.match(r"^\s*//", line):
            continue
        accum = f"{accum} {line}" if accum else line
        if ")" in accum:
            joined.append(accum)
            accum = ""

    pat = re.compile(r'HPX_STD_HEADER\(\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*([01])\s*\)')
    entries: list[str] = []
    for line in joined:
        m = pat.search(line)
        if not m:
            continue
        hdr, guard, is_macro = m.group(1), m.group(2), m.group(3) == "1"
        entries.append(f'    ("{hdr}", "{guard}", {is_macro}),')

    lines = [
        _LICENSE_HEADER.rstrip(),
        "",
        '"""Standard library header metadata (mirrors cmake/standard_headers.inc).',
        "",
        "Generated by tools/sync_bazel.py from cmake/standard_headers.inc.",
        "",
        "Each entry is (header_name, preprocessor_guard, provides_macros).",
        "Headers with provides_macros == True must remain textual in the global module",
        "fragment even when compiling HPX.Core with `import std;`.",
        '"""',
        "",
        "STANDARD_HEADERS = [",
        *entries,
        "]",
        "",
    ]
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--check",
        action="store_true",
        help="Check whether Bazel metadata files are in sync without modifying them.",
    )
    args = parser.parse_args()

    root = Path(__file__).resolve().parent.parent
    targets = {
        root / "bazel/core_modules.bzl": _generate_core_modules_bzl(root),
        root / "bazel/full_modules.bzl": _generate_full_modules_bzl(root),
        root / "bazel/standard_headers.bzl": _generate_standard_headers_bzl(root),
    }

    drifted = False
    for path, expected in targets.items():
        current = path.read_text(encoding="utf-8") if path.is_file() else ""
        if current != expected:
            if args.check:
                drifted = True
                rel = path.relative_to(root)
                diff = difflib.unified_diff(
                    current.splitlines(keepends=True),
                    expected.splitlines(keepends=True),
                    fromfile=f"a/{rel}",
                    tofile=f"b/{rel}",
                )
                sys.stdout.writelines(diff)
            else:
                path.write_text(expected, encoding="utf-8")
                print(f"Updated {path.relative_to(root)}")

    if args.check and drifted:
        print(
            "\nBazel metadata files are out of sync with CMake.\n"
            "Run: python3 tools/sync_bazel.py",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
