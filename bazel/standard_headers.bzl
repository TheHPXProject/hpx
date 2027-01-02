# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""Reads cmake/standard_headers.inc directly into a Starlark repository.

Exposes `@hpx_std_headers//:defs.bzl` with `STANDARD_HEADERS`, a list of
`(header_name, preprocessor_guard, provides_macros)` tuples parsed directly
from `cmake/standard_headers.inc` without any intermediate generated file.
"""

def _parse_standard_headers(text):
    cleaned_lines = []
    for line in text.splitlines():
        idx = line.find("//")
        if idx >= 0:
            line = line[:idx]
        cleaned_lines.append(line)
    flat = " ".join(cleaned_lines)

    entries = []
    for part in flat.split("HPX_STD_HEADER(")[1:]:
        q1_start = part.find('"')
        q1_end = part.find('"', q1_start + 1) if q1_start >= 0 else -1
        q2_start = part.find('"', q1_end + 1) if q1_end >= 0 else -1
        q2_end = part.find('"', q2_start + 1) if q2_start >= 0 else -1
        if q1_start < 0 or q1_end < 0 or q2_start < 0 or q2_end < 0:
            fail("Malformed HPX_STD_HEADER(...) in cmake/standard_headers.inc: " + part[:80])

        hdr = part[q1_start + 1:q1_end]
        guard = part[q2_start + 1:q2_end]

        comma = part.find(",", q2_end + 1)
        close = part.find(")", comma + 1) if comma >= 0 else -1
        if comma < 0 or close < 0:
            fail("Missing macro flag in HPX_STD_HEADER(...) for " + hdr)

        macro_flag = part[comma + 1:close].strip()
        if macro_flag not in ("0", "1"):
            fail("Expected 0 or 1 for macro flag in HPX_STD_HEADER(" + hdr + "), got: " + macro_flag)

        entries.append((hdr, guard, macro_flag == "1"))

    if not entries:
        fail("No HPX_STD_HEADER(...) entries found in cmake/standard_headers.inc")

    return entries

def _standard_headers_repo_impl(repo_ctx):
    text = repo_ctx.read(repo_ctx.attr._src)
    entries = _parse_standard_headers(text)

    lines = [
        '"""Generated at repository fetch time from cmake/standard_headers.inc."""',
        "",
        "STANDARD_HEADERS = [",
    ]
    for hdr, guard, is_macro in entries:
        lines.append('    ("{}", "{}", {}),'.format(hdr, guard, is_macro))
    lines.append("]")
    lines.append("")

    repo_ctx.file("BUILD.bazel", content = 'exports_files(["defs.bzl"])\n', executable = False)
    repo_ctx.file("defs.bzl", content = "\n".join(lines), executable = False)

_standard_headers_repo = repository_rule(
    implementation = _standard_headers_repo_impl,
    attrs = {
        "_src": attr.label(
            default = Label("//:cmake/standard_headers.inc"),
            allow_single_file = True,
        ),
    },
)

def _hpx_std_headers_ext_impl(module_ctx):
    _standard_headers_repo(name = "hpx_std_headers")
    return module_ctx.extension_metadata(reproducible = True)

hpx_std_headers = module_extension(
    implementation = _hpx_std_headers_ext_impl,
)
