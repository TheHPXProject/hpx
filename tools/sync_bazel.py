#!/usr/bin/env python3
# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""Sync (or drift-check) Bazel metadata files from HPX's CMake sources.

Regenerates:
  - bazel/core_modules.bzl (from libs/core/*/CMakeLists.txt)
  - bazel/full_modules.bzl (from libs/full/*/CMakeLists.txt)

Usage:
  python3 tools/sync_bazel.py          # update module metadata in place
  python3 tools/sync_bazel.py --check  # exit non-zero if out of sync
  python3 tools/sync_bazel.py --check-cmake-defines <cmake-build-dir>
                                       # diff bazel/default_defines.bzl against
                                       # CMake's generated defines.hpp files
"""

from __future__ import annotations

import argparse
import ast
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


# Host/compiler/dependency feature-probe macro prefixes discovered by CMake at
# configure time (HPX_PerformCxxFeatureTests.cmake, HPX_AddConfigTest.cmake,
# HPX_SetupAsio.cmake, HPX_SetupBoost.cmake, HPX_SetupDatapar.cmake) that are
# not expected to match 1:1 with Bazel's static Linux baseline.
_PROBE_MACRO_PREFIXES = (
    "ASIO_",
    "BOOST_",
    "HPX_HAVE_C11_",
    "HPX_HAVE_CXX11_",
    "HPX_HAVE_CXX14_",
    "HPX_HAVE_CXX17_",
    "HPX_HAVE_CXX20_",
    "HPX_HAVE_CXX23_",
    "HPX_HAVE_CXX26_",
    "HPX_HAVE_CXX_",
    "HPX_HAVE_BUILTIN_",
    "HPX_HAVE_DATAPAR",
    "HPX_HAVE_STD_",
    "HPX_HAVE_COMPRESSION_",
    "HPX_HAVE_PTHREAD_",
    "HPX_HAVE_LIB",
)

# Intentional root-define differences between CMake and Bazel.
_ALLOWED_CMAKE_ONLY_ROOT_DEFINES = {
    "HPX_PREFIX",  # Emitted by config_defines.hpp.in template
    "HPX_HAVE_TEXTUAL_STD_INCLUDES",  # Emitted by config_defines.hpp.in template
    "HPX_HAVE_GIT_COMMIT",  # VCS metadata
    "HPX_HAVE_MALLOC",  # Allocator selection
    "HPX_HAVE_DEBUG_POSTFIX",  # CMake build-type postfix
    "HPX_HAVE_ELF_HIDDEN_VISIBILITY",  # Compiler flag probe
    "HPX_HAVE_IO_COUNTERS",  # Performance counters/components not in Bazel build
    "HPX_HAVE_MM_PREFETCH",  # CPU probe
    "HPX_HAVE_RDTSC",  # CPU probe
    "HPX_HAVE_RDTSCP",  # CPU probe
    "HPX_HAVE_STABLE_INPLACE_MERGE",  # Stdlib probe
    "HPX_HAVE_STACKTRACES_STATIC_SYMBOLS",  # Emitted as OFF by default in CMake
    "HPX_HAVE_MSVC_NO_UNIQUE_ADDRESS_ATTRIBUTE",  # Compiler probe
    "HPX_HAVE_PARCEL_COALESCING",  # components/ not part of Bazel build
    "HPX_HAVE_FIBER_BASED_COROUTINES",  # Platform coroutine backend probe
    "HPX_HAVE_GENERIC_CONTEXT_COROUTINES",  # Platform coroutine backend probe
    "HPX_HAVE_STACKOVERFLOW_DETECTION",  # Debug-only in CMake
    "HPX_COROUTINE_NO_SEPARATE_CALL_SITES",  # Boost version probe
    "HPX_WITH_PTHREAD_SETNAME_NP",  # Pthread host probe
}

_ALLOWED_BAZEL_ONLY_ROOT_DEFINES = {
    "HPX_HAVE_STATIC_LINKING",  # Bazel links statically by default
}

# Root defines present in both CMake and Bazel whose values legitimately vary
# by host/distro (e.g. CMAKE_INSTALL_LIBDIR = lib64 vs lib).
_ALLOWED_VALUE_DIFF_ROOT_DEFINES = {
    "HPX_DEFAULT_COMPONENT_PATH_SUFFIXES",
}


def _parse_defines_hpp(path: Path) -> dict[str, str]:
    defines: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        m = re.match(r"^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)(?:\s+(.*))?$", line)
        if m:
            defines[m.group(1)] = (m.group(2) or "").strip()
    return defines


def _split_define_entry(entry: str) -> tuple[str, str]:
    if "=" in entry:
        name, val = entry.split("=", 1)
        return name.strip(), val.strip()
    return entry.strip(), ""


def _load_default_defines_bzl(
    path: Path,
) -> tuple[dict[str, str], dict[str, dict[str, str]]]:
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    values: dict[str, object] = {}
    for node in tree.body:
        if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name):
            values[node.targets[0].id] = ast.literal_eval(node.value)

    root_defines = dict(
        _split_define_entry(entry)
        for entry in (
            list(values.get("CORE_DEFAULT_DEFINES", []))  # type: ignore[arg-type]
            + list(values.get("DISTRIBUTED_DEFAULT_DEFINES", []))  # type: ignore[arg-type]
        )
    )
    mod_defines: dict[str, dict[str, str]] = {}
    for mod, entries in dict(values.get("MODULE_DEFAULT_DEFINES", {})).items():  # type: ignore[arg-type]
        mod_defines[mod] = dict(_split_define_entry(e) for e in entries)
    return root_defines, mod_defines


def _is_probe_macro(name: str) -> bool:
    return name.startswith(_PROBE_MACRO_PREFIXES)


def _check_cmake_defines(root: Path, cmake_build_dir: Path) -> int:
    root_hdr = cmake_build_dir / "libs/core/config/include/hpx/config/defines.hpp"
    if not root_hdr.is_file():
        print(f"error: CMake defines header not found: {root_hdr}", file=sys.stderr)
        return 2

    bazel_root, bazel_mods = _load_default_defines_bzl(root / "bazel/default_defines.bzl")
    cmake_root = _parse_defines_hpp(root_hdr)

    missing_root = sorted(
        d
        for d in cmake_root.keys() - bazel_root.keys()
        if d not in _ALLOWED_CMAKE_ONLY_ROOT_DEFINES and not _is_probe_macro(d)
    )
    extra_root = sorted(
        d
        for d in bazel_root.keys() - cmake_root.keys()
        if d not in _ALLOWED_BAZEL_ONLY_ROOT_DEFINES and not _is_probe_macro(d)
    )
    value_mismatches_root = sorted(
        d
        for d in cmake_root.keys() & bazel_root.keys()
        if not _is_probe_macro(d)
        and d not in _ALLOWED_VALUE_DIFF_ROOT_DEFINES
        and cmake_root[d] != bazel_root[d]
    )

    errors: list[str] = []
    if missing_root:
        errors.append("Root defines present in CMake but missing from bazel/default_defines.bzl:")
        errors.extend(f"  + {d}" for d in missing_root)
    if extra_root:
        errors.append("Root defines present in bazel/default_defines.bzl but not in CMake:")
        errors.extend(f"  - {d}" for d in extra_root)
    if value_mismatches_root:
        errors.append("Root define value mismatches between CMake and bazel/default_defines.bzl:")
        errors.extend(
            f"  ~ {d}: CMake={cmake_root[d]!r} vs Bazel={bazel_root[d]!r}"
            for d in value_mismatches_root
        )

    excluded_mods = OPTIONAL_SDK_MODULES | OPTIONAL_FULL_SDK_MODULES
    cmake_mods: dict[str, dict[str, str]] = {}
    for lib_kind in ("core", "full"):
        lib_dir = cmake_build_dir / "libs" / lib_kind
        if not lib_dir.is_dir():
            continue
        for mod_dir in sorted(lib_dir.iterdir()):
            if not mod_dir.is_dir() or mod_dir.name in excluded_mods:
                continue
            hdr = mod_dir / "include/hpx" / mod_dir.name / "config/defines.hpp"
            if hdr.is_file():
                defs = _parse_defines_hpp(hdr)
                if defs:
                    cmake_mods[mod_dir.name] = defs

    for mod in sorted(set(cmake_mods) | set(bazel_mods)):
        c_defs = cmake_mods.get(mod, {})
        b_defs = bazel_mods.get(mod, {})
        if c_defs != b_defs:
            errors.append(f"Module '{mod}' config/defines.hpp mismatch:")
            for d in sorted(c_defs.keys() - b_defs.keys()):
                errors.append(f"  + {d} (in CMake, missing from bazel/default_defines.bzl)")
            for d in sorted(b_defs.keys() - c_defs.keys()):
                errors.append(f"  - {d} (in bazel/default_defines.bzl, not in CMake)")
            for d in sorted(c_defs.keys() & b_defs.keys()):
                if c_defs[d] != b_defs[d]:
                    errors.append(
                        f"  ~ {d}: CMake={c_defs[d]!r} vs Bazel={b_defs[d]!r}"
                    )

    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1

    print("bazel/default_defines.bzl matches CMake generated defines.hpp.")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--check",
        action="store_true",
        help="Check whether Bazel module metadata files are in sync without modifying them.",
    )
    parser.add_argument(
        "--check-cmake-defines",
        type=Path,
        metavar="CMAKE_BUILD_DIR",
        help="Compare bazel/default_defines.bzl against defines.hpp files in a configured CMake build dir.",
    )
    args = parser.parse_args()

    root = Path(__file__).resolve().parent.parent

    if args.check_cmake_defines is not None:
        return _check_cmake_defines(root, args.check_cmake_defines)

    targets = {
        root / "bazel/core_modules.bzl": _generate_core_modules_bzl(root),
        root / "bazel/full_modules.bzl": _generate_full_modules_bzl(root),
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
