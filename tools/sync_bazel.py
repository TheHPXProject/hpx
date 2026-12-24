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
  - bazel/default_defines.bzl  (from CMakeLists.txt and module CMakeLists.txt)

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


# Root CMake BOOL options whose corresponding HPX_HAVE_* defines are tracked
# in bazel/default_defines.bzl. Options excluded here are intentionally omitted
# (e.g. HPX_WITH_PARCEL_COALESCING requires components/, which are not yet part
# of the Bazel build; tracing/compiler-warning/test/example flags do not apply).
_TRACKED_ROOT_CORE_OPTIONS = [
    ("HPX_WITH_LOGGING", "HPX_HAVE_LOGGING"),
    ("HPX_WITH_STACKTRACES", "HPX_HAVE_STACKTRACES"),
    ("HPX_WITH_STACKTRACES_DEMANGLE_SYMBOLS", "HPX_HAVE_STACKTRACES_DEMANGLE_SYMBOLS"),
    ("HPX_WITH_THREAD_IDLE_RATES", "HPX_HAVE_THREAD_IDLE_RATES"),
    ("HPX_WITH_THREAD_CUMULATIVE_COUNTS", "HPX_HAVE_THREAD_CUMULATIVE_COUNTS"),
    ("HPX_WITH_THREAD_STEALING_COUNTS", "HPX_HAVE_THREAD_STEALING_COUNTS"),
    ("HPX_WITH_THREAD_LOCAL_STORAGE", "HPX_HAVE_THREAD_LOCAL_STORAGE"),
    ("HPX_WITH_SCHEDULER_LOCAL_STORAGE", "HPX_HAVE_SCHEDULER_LOCAL_STORAGE"),
    ("HPX_WITH_THREAD_DEBUG_INFO", "HPX_HAVE_THREAD_DESCRIPTION"),
    ("HPX_WITH_THREAD_DEBUG_INFO", "HPX_HAVE_THREAD_PARENT_REFERENCE"),
    ("HPX_WITH_THREAD_DEBUG_INFO", "HPX_HAVE_THREAD_PHASE_INFORMATION"),
    ("HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS", "HPX_HAVE_TASK_SIZE_DEFAULT_PARAMETERS"),
    (
        "HPX_WITH_SUSPENDING_FORK_JOIN_EXECUTOR_AS_DEFAULT",
        "HPX_HAVE_SUSPENDING_FORK_JOIN_EXECUTOR_AS_DEFAULT",
    ),
    ("HPX_WITH_IO_POOL", "HPX_HAVE_IO_POOL"),
    ("HPX_WITH_TIMER_POOL", "HPX_HAVE_TIMER_POOL"),
    ("HPX_WITH_THREAD_GUARD_PAGE", "HPX_HAVE_THREAD_GUARD_PAGE"),
    ("HPX_WITH_THREAD_STACK_MMAP", "HPX_HAVE_THREAD_STACK_MMAP"),
    ("HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF", "HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF"),
    ("HPX_WITH_TUPLE_RVALUE_SWAP", "HPX_HAVE_TUPLE_RVALUE_SWAP"),
    ("HPX_WITH_WORK_REQUESTING_SCHEDULERS", "HPX_HAVE_WORK_REQUESTING_SCHEDULERS"),
]

_TRACKED_ROOT_DISTRIBUTED_OPTIONS = [
    (
        "HPX_WITH_AUTOMATIC_SERIALIZATION_REGISTRATION",
        "HPX_HAVE_AUTOMATIC_SERIALIZATION_REGISTRATION",
    ),
    ("HPX_WITH_DISTRIBUTED_RUNTIME", "HPX_HAVE_DISTRIBUTED_RUNTIME"),
    ("HPX_WITH_NETWORKING", "HPX_HAVE_NETWORKING"),
    ("HPX_WITH_PARCELPORT_TCP", "HPX_HAVE_PARCELPORT_TCP"),
    ("HPX_WITH_SUPERVISION", "HPX_HAVE_SUPERVISION"),
]

# Root CMake BOOL options intentionally not mapped to Bazel default defines
# (build/test/example/warning/fetch/optional-SDK/component flags). Any new
# root BOOL option not listed here or in _TRACKED_ROOT_*_OPTIONS causes
# tools/sync_bazel.py to fail loudly so the two builds cannot silently drift.
_IGNORED_ROOT_BOOL_OPTIONS = {
    "HPX_FILESYSTEM_WITH_BOOST_FILESYSTEM_COMPATIBILITY",
    "HPX_ITERATOR_SUPPORT_WITH_BOOST_ITERATOR_TRAVERSAL_TAG_COMPATIBILITY",
    "HPX_LIKWID_WITH_LIKWID",
    "HPX_OPENSHMEM_REQUIRE_UCX",
    "HPX_WITH_AGAS_DUMP_REFCNT_ENTRIES",
    "HPX_WITH_APEX",
    "HPX_WITH_APEX_NO_UPDATE",
    "HPX_WITH_ASSERTS_AS_CONTRACT_ASSERTS",
    "HPX_WITH_ASYNC_MPI",
    "HPX_WITH_ATTACH_DEBUGGER_ON_TEST_FAILURE",
    "HPX_WITH_BACKGROUND_THREAD_COUNTERS",
    "HPX_WITH_BUILD_BINARY_PACKAGE",
    "HPX_WITH_CHECK_MODULE_DEPENDENCIES",
    "HPX_WITH_COMPILER_WARNINGS",
    "HPX_WITH_COMPILER_WARNINGS_AS_ERRORS",
    "HPX_WITH_COMPILE_ONLY_TESTS",
    "HPX_WITH_COMPRESSION_BZIP2",
    "HPX_WITH_COMPRESSION_SNAPPY",
    "HPX_WITH_COMPRESSION_ZLIB",
    "HPX_WITH_CONTRACTS",
    "HPX_WITH_COROUTINE_COUNTERS",
    "HPX_WITH_CUDA",
    "HPX_WITH_CXX20_STD_EXECUTION_POLICES",
    "HPX_WITH_CXX_MODULES",
    "HPX_WITH_CXX_MODULE_STD",
    "HPX_WITH_DEPRECATION_WARNINGS",
    "HPX_WITH_DEVICE_CONDUIT_NCCL",
    "HPX_WITH_DEVICE_CONDUIT_UCX",
    "HPX_WITH_DISABLED_SIGNAL_EXCEPTION_HANDLERS",
    "HPX_WITH_DOCUMENTATION",
    "HPX_WITH_EXAMPLES",
    "HPX_WITH_EXAMPLES_HDF5",
    "HPX_WITH_EXAMPLES_OPENMP",
    "HPX_WITH_EXAMPLES_QT4",
    "HPX_WITH_EXAMPLES_TASKBENCH",
    "HPX_WITH_FAIL_COMPILE_TESTS",
    "HPX_WITH_FAULT_TOLERANCE",
    "HPX_WITH_FETCH_APEX",
    "HPX_WITH_FETCH_ASIO",
    "HPX_WITH_FETCH_BOOST",
    "HPX_WITH_FETCH_HWLOC",
    "HPX_WITH_FETCH_LCI",
    "HPX_WITH_FETCH_LCW",
    "HPX_WITH_FETCH_STDEXEC",
    "HPX_WITH_FORCE_DISCONNECT",
    "HPX_WITH_FULL_RPATH",
    "HPX_WITH_GCC_VERSION_CHECK",
    "HPX_WITH_GENERIC_CONTEXT_COROUTINES",
    "HPX_WITH_GIT_HOOKS",
    "HPX_WITH_HIDDEN_VISIBILITY",
    "HPX_WITH_HIP",
    "HPX_WITH_HIPSYCL",
    "HPX_WITH_IGNORE_COMPILER_COMPATIBILITY",
    "HPX_WITH_IO_COUNTERS",
    "HPX_WITH_ITTNOTIFY",
    "HPX_WITH_LCI_BOOTSTRAP_MPI",
    "HPX_WITH_MODULES_AS_STATIC_LIBRARIES",
    "HPX_WITH_MODULE_COMPATIBILITY_HEADERS",
    "HPX_WITH_NANOBENCH",
    "HPX_WITH_NICE_THREADLEVEL",
    "HPX_WITH_PAPI",
    "HPX_WITH_PARALLEL_TESTS_BIND_NONE",
    "HPX_WITH_PARCELPORT_ACTION_COUNTERS",
    "HPX_WITH_PARCELPORT_COUNTERS",
    "HPX_WITH_PARCELPORT_CUDA_SUPPORT",
    "HPX_WITH_PARCELPORT_GASNET",
    "HPX_WITH_PARCELPORT_HIP_SUPPORT",
    "HPX_WITH_PARCELPORT_LCI",
    "HPX_WITH_PARCELPORT_LCW",
    "HPX_WITH_PARCELPORT_LIBFABRIC",
    "HPX_WITH_PARCELPORT_MPI",
    "HPX_WITH_PARCELPORT_MPI_MULTITHREADED",
    "HPX_WITH_PARCELPORT_OPENSHMEM",
    "HPX_WITH_PARCEL_COALESCING",
    "HPX_WITH_PARCEL_PROFILING",
    "HPX_WITH_PKGCONFIG",
    "HPX_WITH_PRECOMPILED_HEADERS",
    "HPX_WITH_PSEUDO_DEPENDENCIES",
    "HPX_WITH_RPM",
    "HPX_WITH_RUN_MAIN_EVERYWHERE",
    "HPX_WITH_SANITIZERS",
    "HPX_WITH_SPINLOCK_DEADLOCK_DETECTION",
    "HPX_WITH_STACKOVERFLOW_DETECTION",
    "HPX_WITH_STACKTRACES_STATIC_SYMBOLS",
    "HPX_WITH_STATIC_EXE_LINKING",
    "HPX_WITH_STATIC_LINKING",
    "HPX_WITH_SUPPORT_NO_UNIQUE_ADDRESS_ATTRIBUTE",
    "HPX_WITH_SYCL",
    "HPX_WITH_TESTS",
    "HPX_WITH_TESTS_BENCHMARKS",
    "HPX_WITH_TESTS_DEBUG_LOG",
    "HPX_WITH_TESTS_EXAMPLES",
    "HPX_WITH_TESTS_EXTERNAL_BUILD",
    "HPX_WITH_TESTS_HEADERS",
    "HPX_WITH_TESTS_REGRESSIONS",
    "HPX_WITH_TESTS_RUN_BENCHMARKS",
    "HPX_WITH_TESTS_UNIT",
    "HPX_WITH_THREAD_BACKTRACE_ON_SUSPENSION",
    "HPX_WITH_THREAD_CREATION_AND_CLEANUP_RATES",
    "HPX_WITH_THREAD_DESCRIPTION_FULL",
    "HPX_WITH_THREAD_FULLBACKTRACE_ON_SUSPENSION",
    "HPX_WITH_THREAD_QUEUE_WAITTIME",
    "HPX_WITH_THREAD_TARGET_ADDRESS",
    "HPX_WITH_THRUST",
    "HPX_WITH_TOOLS",
    "HPX_WITH_TRACING_CAUSAL_EVENTS",
    "HPX_WITH_TRACING_LIFECYCLE_EVENTS",
    "HPX_WITH_TRACING_LOCK_EVENTS",
    "HPX_WITH_TRACING_MESSAGE_CALLSTACKS",
    "HPX_WITH_TRACING_WORK_STEALING_EVENTS",
    "HPX_WITH_TRACY",
    "HPX_WITH_TRACY_VERBOSE",
    "HPX_WITH_TUNING_TOOL",
    "HPX_WITH_UNITY_BUILD",
    "HPX_WITH_VALGRIND",
    "HPX_WITH_VERIFY_LOCKS",
    "HPX_WITH_VERIFY_LOCKS_BACKTRACE",
    "HPX_WITH_VIM_YCM",
}

# Module options inside inactive CMake branches (e.g. gated behind C++26
# contracts, which are OFF by default) that must not be enabled in Bazel's
# default configuration.
_INACTIVE_MODULE_OPTIONS = {
    "HPX_CONTRACTS_WITH_ASSERTS_AS_CONTRACT_ASSERTS",
}

# Baseline C++20/platform/numeric defines always set by the Bazel build
# (mirroring CMake feature probes and numeric defaults).
_STATIC_CORE_DEFINES = [
    'HPX_DEFAULT_COMPONENT_PATH_SUFFIXES="/lib/hpx:/bin/hpx"',
    "HPX_HAVE_CXX20_ATOMIC_REF",
    "HPX_HAVE_CXX20_COROUTINES",
    "HPX_HAVE_CXX20_STD_BIT_CAST",
    "HPX_HAVE_CXX20_STD_DISABLE_SIZED_RANGE",
    "HPX_HAVE_CXX20_STD_IDENTITY",
    "HPX_HAVE_CXX20_STD_RANGES_ITER_SWAP",
    "HPX_HAVE_CXX20_STD_SOURCE_LOCATION",
    "HPX_HAVE_CXX20_STD_SPAN",
    "HPX_HAVE_CXX_ATOMIC_BUILTINS",
    "HPX_HAVE_MAX_CPU_COUNT=256",
    "HPX_HAVE_MAX_NUMA_DOMAIN_COUNT=8",
    "HPX_HAVE_MORE_THAN_64_THREADS",
    "HPX_HAVE_SPINLOCK_POOL_NUM=128",
    "HPX_HAVE_STATIC_LINKING",
    "HPX_HAVE_STDEXEC",
    "HPX_HAVE_STD_ATOMIC_WAIT",
    "HPX_HAVE_UNISTD_H",
    "HPX_ZERO_COPY_SERIALIZATION_THRESHOLD=8192",
]


def _parse_cmake_tokens(body: str) -> list[str]:
    out: list[str] = []
    in_q = False
    esc = False
    in_comment = False
    for ch in body:
        if in_comment:
            if ch == "\n":
                in_comment = False
                out.append(ch)
            continue
        if esc:
            out.append(ch)
            esc = False
            continue
        if ch == "\\" and in_q:
            out.append(ch)
            esc = True
            continue
        if ch == '"':
            in_q = not in_q
            out.append(ch)
            continue
        if ch == "#" and not in_q:
            in_comment = True
            continue
        out.append(ch)
    return re.findall(r'"(?:\\.|[^"\\])*"|\S+', "".join(out), re.S)


def _parse_bool_hpx_options(text: str, source_label: str) -> dict[str, bool]:
    # Resolve simple top-level `set(VAR ON|OFF)` variables used as defaults
    # (e.g. `set(HPX_WITH_WORK_REQUESTING_SCHEDULERS_DEFAULT ON)`).
    var_defaults: dict[str, str] = {}
    for line in text.splitlines():
        m_set = re.match(r"^\s*set\(\s*([A-Za-z0-9_]+)\s+(ON|OFF|TRUE|FALSE)\s*\)", line, re.IGNORECASE)
        if m_set and m_set.group(1) not in var_defaults:
            var_defaults[m_set.group(1)] = m_set.group(2).upper()

    opts: dict[str, bool] = {}
    unparseable: list[tuple[str, str]] = []
    pos = 0
    while True:
        m = re.search(r"\bhpx_option\s*\(", text[pos:])
        if not m:
            break
        start = pos + m.end()
        depth = 1
        in_q = False
        esc = False
        i = start
        while i < len(text) and depth > 0:
            ch = text[i]
            if esc:
                esc = False
            elif ch == "\\" and in_q:
                esc = True
            elif ch == '"':
                in_q = not in_q
            elif not in_q:
                if ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
            i += 1
        toks = _parse_cmake_tokens(text[start : i - 1])
        if len(toks) >= 4 and toks[1] == "BOOL":
            name = toks[0]
            default = toks[3].strip('"')
            var_m = re.match(r"^\$\{([A-Za-z0-9_]+)\}$", default)
            if var_m:
                vname = var_m.group(1)
                if vname in opts:
                    default = "ON" if opts[vname] else "OFF"
                elif vname in var_defaults:
                    default = var_defaults[vname]
            default_upper = default.upper()
            if default_upper in ("ON", "TRUE"):
                opts[name] = True
            elif default_upper in ("OFF", "FALSE"):
                opts[name] = False
            else:
                unparseable.append((name, toks[3]))
        pos = i

    if unparseable:
        details = "\n".join(f"  - {n}: default={d!r}" for n, d in unparseable)
        raise SystemExit(
            f"Error: could not parse BOOL hpx_option default(s) in {source_label}:\n"
            f"{details}\n"
            "Update _parse_bool_hpx_options in tools/sync_bazel.py to handle these."
        )
    return opts


def _generate_default_defines_bzl(root: Path) -> str:
    root_txt = (root / "CMakeLists.txt").read_text(encoding="utf-8", errors="replace")
    root_opts = _parse_bool_hpx_options(root_txt, "CMakeLists.txt")

    known_root = (
        {o for o, _ in _TRACKED_ROOT_CORE_OPTIONS}
        | {o for o, _ in _TRACKED_ROOT_DISTRIBUTED_OPTIONS}
        | _IGNORED_ROOT_BOOL_OPTIONS
    )
    unknown_root = sorted(set(root_opts) - known_root)
    if unknown_root:
        details = "\n".join(
            f"  - {o} (default: {'ON' if root_opts[o] else 'OFF'})"
            for o in unknown_root
        )
        raise SystemExit(
            "Error: unknown BOOL hpx_option(s) in CMakeLists.txt:\n"
            f"{details}\n"
            "Add each option to _TRACKED_ROOT_CORE_OPTIONS, "
            "_TRACKED_ROOT_DISTRIBUTED_OPTIONS, or _IGNORED_ROOT_BOOL_OPTIONS "
            "in tools/sync_bazel.py."
        )

    core_defines = list(_STATIC_CORE_DEFINES)
    for opt_name, define_name in _TRACKED_ROOT_CORE_OPTIONS:
        if root_opts.get(opt_name, False):
            core_defines.append(define_name)
    core_defines = sorted(set(core_defines))

    distributed_defines: list[str] = []
    for opt_name, define_name in _TRACKED_ROOT_DISTRIBUTED_OPTIONS:
        if root_opts.get(opt_name, False):
            distributed_defines.append(define_name)
    distributed_defines = sorted(set(distributed_defines))

    # Per-module default-ON BOOL options -> hpx/<mod>/config/defines.hpp
    module_defines: dict[str, list[str]] = {}
    for base, skip in (
        ("libs/core", OPTIONAL_SDK_MODULES),
        ("libs/full", OPTIONAL_FULL_SDK_MODULES),
    ):
        for cm in sorted((root / base).glob("*/CMakeLists.txt")):
            mod = cm.parent.name
            if mod in skip:
                continue
            txt = cm.read_text(encoding="utf-8", errors="replace")
            mod_opts = _parse_bool_hpx_options(txt, cm.relative_to(root).as_posix())
            defs: list[str] = []
            for opt_name, is_on in sorted(mod_opts.items()):
                if not is_on or opt_name in _INACTIVE_MODULE_OPTIONS:
                    continue
                # Map HPX_<MOD>_WITH_<X> -> HPX_<MOD>_HAVE_<X>
                have_name = opt_name.replace("_WITH_", "_HAVE_", 1)
                if have_name in txt:
                    defs.append(have_name)
            if mod == "contracts":
                defs.extend(
                    [
                        "HPX_HAVE_CONTRACTS_MODE_IGNORE=1",
                        "HPX_HAVE_CONTRACTS_MODE_OBSERVE=2",
                        "HPX_HAVE_CONTRACTS_MODE_ENFORCE=3",
                        "HPX_HAVE_CONTRACTS_MODE_QUICK_ENFORCE=4",
                        "HPX_HAVE_CONTRACTS_MODE=HPX_HAVE_CONTRACTS_MODE_IGNORE",
                    ]
                )
            if defs:
                module_defines[mod] = sorted(set(defs))

    def _fmt_list(name: str, items: list[str]) -> str:
        lines = [f"{name} = ["]
        for item in items:
            escaped = item.replace("\\", "\\\\").replace('"', '\\"')
            lines.append(f'    "{escaped}",')
        lines.append("]")
        return "\n".join(lines)

    sections = [
        _LICENSE_HEADER.rstrip(),
        "",
        '"""Default HPX configuration defines synchronized with CMake defaults.',
        "",
        "Generated by tools/sync_bazel.py from CMakeLists.txt and module CMakeLists.txt.",
        '"""',
        "",
        _fmt_list("CORE_DEFAULT_DEFINES", core_defines),
        "",
        "# Distributed runtime defines (HPX_HAVE_PARCEL_COALESCING is omitted because",
        "# components/ are not part of the Bazel build).",
        _fmt_list("DISTRIBUTED_DEFAULT_DEFINES", distributed_defines),
        "",
        "# Per-module defines written to hpx/<mod>/config/defines.hpp.",
        _format_str_list_dict("MODULE_DEFAULT_DEFINES", module_defines),
        "",
    ]
    return "\n".join(sections)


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
        root / "bazel/default_defines.bzl": _generate_default_defines_bzl(root),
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
