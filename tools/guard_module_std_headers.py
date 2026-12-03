#!/usr/bin/env python3
#
# Copyright (c) 2026 Mohammad Izaan
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""
Helper script to apply include guards around standard library #include
directives in HPX module headers for C++ module BMI compilation.

Standard library includes in module headers are enclosed in:
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <vector>
#endif

Macro-providing headers (<version>, <cassert>, <cstdint>, etc.) are left alone
so that their macros remain available in the Global Module Fragment.
"""

import argparse
import os
import re
import sys


HEADER_DEF_RE = re.compile(
    r'HPX_STD_HEADER\(\s*"([^"]+)",\s*"([^"]*)",\s*([01])\)'
)


def load_standard_headers():
    """Load standard library headers and macro headers from standard_headers.inc."""
    inc_file = os.path.normpath(
        os.path.join(
            os.path.dirname(__file__), "..", "cmake", "standard_headers.inc"
        )
    )
    headers = set()
    macro_headers = set()
    with open(inc_file, "r", encoding="utf-8") as f:
        content = f.read()
    for m in HEADER_DEF_RE.finditer(content):
        name, guard, is_macro = m.groups()
        headers.add(name)
        if is_macro == "1":
            macro_headers.add(name)
    return headers, macro_headers


STANDARD_HEADERS, MACRO_HEADERS = load_standard_headers()

GUARD_OPEN = "#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)\n"
GUARD_CLOSE = "#endif\n"

GUARD_RE = re.compile(
    r"^\s*#\s*(?:if\s+(?:defined\s*\(\s*HPX_HAVE_TEXTUAL_STD_INCLUDES\s*\)|"
    r"HPX_HAVE_TEXTUAL_STD_INCLUDES\b|"
    r"!\s*\(\s*defined\s*\(\s*HPX_COMPILE_BMI\s*\)\s*&&"
    r"\s*defined\s*\(\s*HPX_HAVE_CXX_MODULE_STD\s*\)\s*\)|"
    r"!\s*\(\s*defined\s*\(\s*HPX_HAVE_CXX_MODULE_STD\s*\)\s*&&"
    r"\s*defined\s*\(\s*HPX_COMPILE_BMI\s*\)\s*\)|"
    r"!defined\s*\(\s*HPX_COMPILE_BMI\s*\)\s*\|\|"
    r"\s*!defined\s*\(\s*HPX_HAVE_CXX_MODULE_STD\s*\)|"
    r"!defined\s*\(\s*HPX_HAVE_CXX_MODULE_STD\s*\)\s*\|\|"
    r"\s*!defined\s*\(\s*HPX_COMPILE_BMI\s*\))|"
    r"ifdef\s+HPX_HAVE_TEXTUAL_STD_INCLUDES\b)\s*(?:(?://.*|/\*.*?\*/)\s*)*$"
)
IF_RE = re.compile(r"^\s*#\s*(if|ifdef|ifndef)\b")
ELIF_ELSE_RE = re.compile(r"^\s*#\s*(elif|elifdef|elifndef|else)\b")
ENDIF_RE = re.compile(r"^\s*#\s*endif\b")
INCLUDE_RE = re.compile(r"^\s*#\s*include\s*<([a-zA-Z0-9_/.]+)>(.*)$")
CONFIG_RE = re.compile(r"^\s*#\s*include\s*<hpx/config\.hpp>")


def strip_line_comments(
    line, in_block_comment, in_line_comment, in_raw_string, raw_delimiter
):
    """Strip comments from line while tracking multi-line comment & string states."""
    if in_line_comment:
        stripped = line.rstrip("\r\n")
        if stripped.endswith("\\"):
            return "", in_block_comment, True, in_raw_string, raw_delimiter
        return "", in_block_comment, False, in_raw_string, raw_delimiter

    clean = []
    i = 0
    n = len(line)
    in_string = False
    in_char = False

    while i < n:
        if in_block_comment:
            if i + 1 < n and line[i] == "*" and line[i + 1] == "/":
                in_block_comment = False
                i += 2
                if not clean or clean[-1] != " ":
                    clean.append(" ")
            else:
                i += 1
        elif in_raw_string:
            end_marker = ")" + raw_delimiter + '"'
            if line[i : i + len(end_marker)] == end_marker:
                in_raw_string = False
                raw_delimiter = ""
                i += len(end_marker)
            else:
                i += 1
        elif in_string:
            if line[i] == "\\" and i + 1 < n:
                clean.append(line[i : i + 2])
                i += 2
            elif line[i] == '"':
                in_string = False
                clean.append(line[i])
                i += 1
            else:
                clean.append(line[i])
                i += 1
        elif in_char:
            if line[i] == "\\" and i + 1 < n:
                clean.append(line[i : i + 2])
                i += 2
            elif line[i] == "'":
                in_char = False
                clean.append(line[i])
                i += 1
            else:
                clean.append(line[i])
                i += 1
        else:
            if i + 1 < n and line[i] == "/" and line[i + 1] == "*":
                in_block_comment = True
                i += 2
            elif i + 1 < n and line[i] == "/" and line[i + 1] == "/":
                stripped = line.rstrip("\r\n")
                if stripped.endswith("\\"):
                    in_line_comment = True
                break
            elif i + 1 < n and line[i] == "R" and line[i + 1] == '"':
                paren_pos = line.find("(", i + 2)
                if paren_pos != -1:
                    raw_delimiter = line[i + 2 : paren_pos]
                    in_raw_string = True
                    i = paren_pos + 1
                else:
                    clean.append(line[i])
                    i += 1
            elif line[i] == '"':
                in_string = True
                clean.append(line[i])
                i += 1
            elif line[i] == "'":
                # In C++, an apostrophe between digits is a numeric digit separator,
                # not the start of a character literal (e.g. 1'000).
                is_digit_separator = (
                    clean
                    and (clean[-1].isalnum() or clean[-1] in "._")
                    and (
                        i + 1 < n
                        and (line[i + 1].isalnum() or line[i + 1] == "'")
                    )
                )
                if is_digit_separator:
                    clean.append(line[i])
                    i += 1
                else:
                    in_char = True
                    clean.append(line[i])
                    i += 1
            else:
                clean.append(line[i])
                i += 1

    return (
        "".join(clean).strip(),
        in_block_comment,
        in_line_comment,
        in_raw_string,
        raw_delimiter,
    )


def guard_file(filepath):
    """Apply include guards around standard library includes in filepath."""
    with open(filepath, "r", encoding="utf-8") as f:
        content = f.read()

    lines = content.splitlines(keepends=True)

    unguarded_ranges = []
    unguarded_insert_anchor = {}
    unconditional_config_idx = None
    in_block_comment = False
    in_line_comment = False
    in_raw_string = False
    raw_delimiter = ""
    if_stack = []
    starts_in_block_comment = [False] * len(lines)
    ends_in_block_comment = [False] * len(lines)
    ends_in_line_comment = [False] * len(lines)

    # First pass: track per-physical-line comment/raw-string state and build
    # logical preprocessing lines (splicing backslash-newline continuations
    # outside raw strings) while retaining physical [start_idx, end_idx] spans.
    logical_lines = []
    i = 0
    while i < len(lines):
        start_phys = i
        logical_clean_parts = []
        logical_raw_parts = []

        while i < len(lines):
            line = lines[i]
            starts_in_block_comment[i] = in_block_comment
            was_in_raw = in_raw_string
            (
                clean_part,
                in_block_comment,
                in_line_comment,
                in_raw_string,
                raw_delimiter,
            ) = strip_line_comments(
                line,
                in_block_comment,
                in_line_comment,
                in_raw_string,
                raw_delimiter,
            )
            ends_in_block_comment[i] = in_block_comment
            ends_in_line_comment[i] = in_line_comment
            logical_raw_parts.append(line)

            stripped_eol = line.rstrip("\r\n")
            if not was_in_raw and stripped_eol.endswith("\\"):
                if clean_part.endswith("\\"):
                    clean_part = clean_part[:-1]
                logical_clean_parts.append(clean_part)
                i += 1
                continue
            logical_clean_parts.append(clean_part)
            break

        end_phys = min(i, len(lines) - 1)
        logical_lines.append(
            (
                start_phys,
                end_phys,
                "".join(logical_clean_parts).strip(),
                "".join(logical_raw_parts),
            )
        )
        i += 1

    for start_phys, end_phys, clean, raw_logical in logical_lines:
        if not clean:
            continue

        if CONFIG_RE.match(clean) and not if_stack:
            if unconditional_config_idx is None:
                unconditional_config_idx = start_phys

        if GUARD_RE.match(clean):
            if_stack.append(
                {"is_guard": True, "in_else": False, "start_idx": start_phys}
            )
        elif IF_RE.match(clean):
            if_stack.append(
                {"is_guard": False, "in_else": False, "start_idx": start_phys}
            )
        elif ELIF_ELSE_RE.match(clean):
            if if_stack and if_stack[-1]["is_guard"]:
                if_stack[-1]["in_else"] = True
        elif ENDIF_RE.match(clean):
            if if_stack:
                if_stack.pop()

        m = INCLUDE_RE.match(clean)
        if m:
            header = m.group(1)
            if "hpxinspect:nostdincludeguard" in raw_logical:
                continue
            if header in MACRO_HEADERS:
                continue
            is_guarded = any(
                f["is_guard"] and not f["in_else"] for f in if_stack
            )
            if header in STANDARD_HEADERS and not is_guarded:
                unguarded_ranges.append((start_phys, end_phys))
                unguarded_insert_anchor[(start_phys, end_phys)] = (
                    if_stack[0]["start_idx"] if if_stack else start_phys
                )

    if not unguarded_ranges:
        return 0

    # Group contiguous blocks of unguarded includes
    groups = []
    current_group = []
    for inc_span in unguarded_ranges:
        if not current_group:
            current_group.append(inc_span)
        elif inc_span[0] == current_group[-1][1] + 1:
            current_group.append(inc_span)
        else:
            groups.append(current_group)
            current_group = [inc_span]
    if current_group:
        groups.append(current_group)

    first_guard_anchor = unguarded_insert_anchor[groups[0][0]]

    # Compute expanded guard ranges and merge any overlapping ranges.
    # Also track (min_inc, max_inc) so boundary splits only happen on lines
    # that were expanded past the guarded includes themselves.
    expanded_ranges = []
    for grp in groups:
        inc_start = grp[0][0]
        inc_end = grp[-1][1]
        start_idx = inc_start
        end_idx = inc_end
        while start_idx > 0 and starts_in_block_comment[start_idx]:
            start_idx -= 1
        while end_idx + 1 < len(lines) and (
            ends_in_block_comment[end_idx] or ends_in_line_comment[end_idx]
        ):
            end_idx += 1
        if expanded_ranges and start_idx <= expanded_ranges[-1][1]:
            prev_start, prev_end, prev_inc_start, prev_inc_end = (
                expanded_ranges[-1]
            )
            expanded_ranges[-1] = (
                prev_start,
                max(prev_end, end_idx),
                min(prev_inc_start, inc_start),
                max(prev_inc_end, inc_end),
            )
        else:
            expanded_ranges.append((start_idx, end_idx, inc_start, inc_end))

    num_orig_lines = len(lines)

    # Apply guards backwards so line numbers remain valid
    for start_idx, end_idx, inc_start, inc_end in reversed(expanded_ranges):
        line_ending = "\r\n" if lines[end_idx].endswith("\r\n") else "\n"
        if not lines[end_idx].endswith(("\n", "\r\n")):
            lines[end_idx] += line_ending

        # If end_idx was expanded past the last include and closes a spanning
        # block comment with trailing code, split after */ outside the guard.
        if (
            end_idx > inc_end
            and end_idx > 0
            and ends_in_block_comment[end_idx - 1]
            and not ends_in_block_comment[end_idx]
        ):
            close_pos = lines[end_idx].find("*/")
            if close_pos != -1:
                after = lines[end_idx][close_pos + 2 :]
                if after.strip():
                    lines[end_idx] = (
                        lines[end_idx][: close_pos + 2] + line_ending
                    )
                    lines.insert(end_idx + 1, after.lstrip(" \t"))

        lines.insert(end_idx + 1, GUARD_CLOSE)

        # If start_idx was expanded before the first include and opens a
        # spanning block comment with leading code, split before /*.
        if (
            start_idx < inc_start
            and start_idx + 1 < num_orig_lines
            and starts_in_block_comment[start_idx + 1]
            and not starts_in_block_comment[start_idx]
        ):
            open_pos = lines[start_idx].rfind("/*")
            if open_pos != -1:
                before = lines[start_idx][:open_pos]
                if before.strip():
                    open_ending = (
                        "\r\n" if lines[start_idx].endswith("\r\n") else "\n"
                    )
                    after_open = lines[start_idx][open_pos:]
                    lines[start_idx] = before.rstrip(" \t") + open_ending
                    lines.insert(start_idx + 1, after_open)
                    start_idx += 1

        lines.insert(start_idx, GUARD_OPEN)
        if start_idx <= first_guard_anchor:
            first_guard_anchor = start_idx

    # Ensure <hpx/config.hpp> is included unconditionally before every guard
    if (
        unconditional_config_idx is None
        or unconditional_config_idx > groups[0][0][0]
    ):
        while (
            first_guard_anchor > 0
            and starts_in_block_comment[first_guard_anchor]
        ):
            first_guard_anchor -= 1
        lines.insert(first_guard_anchor, "#include <hpx/config.hpp>\n\n")

    with open(filepath, "w", encoding="utf-8") as f:
        f.writelines(lines)

    return len(unguarded_ranges)


REPO_ROOT = os.path.realpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
)
PROTECTED_INCLUDE_DIRS = tuple(
    os.path.realpath(os.path.join(REPO_ROOT, "libs", "core", mod, "include"))
    for mod in ("config", "config_registry")
)


def is_protected_header(filepath):
    """Return True if filepath is under a protected module include directory."""
    resolved = os.path.realpath(filepath)
    for protected_dir in PROTECTED_INCLUDE_DIRS:
        try:
            if os.path.commonpath([resolved, protected_dir]) == protected_dir:
                return True
        except ValueError:
            continue
    return False


def find_headers(path):
    """Yield all non-protected C++ header files in path."""
    for root, _, files in os.walk(path):
        for f in files:
            if f.endswith((".hpp", ".h", ".hxx", ".ipp")):
                filepath = os.path.join(root, f)
                if not is_protected_header(filepath):
                    yield filepath


def main():
    parser = argparse.ArgumentParser(
        description=(
            "Apply include guards around standard library includes in "
            "HPX headers."
        )
    )
    parser.add_argument(
        "targets",
        nargs="+",
        help="Module directories, include paths, or header files.",
    )
    args = parser.parse_args()

    total_modified = 0
    total_guarded = 0

    for target in args.targets:
        if os.path.isfile(target):
            files = [] if is_protected_header(target) else [target]
        elif os.path.isdir(target):
            include_dir = os.path.join(target, "include")
            search_dir = include_dir if os.path.isdir(include_dir) else target
            files = list(find_headers(search_dir))
        else:
            print(f"Error: target not found: {target}", file=sys.stderr)
            continue

        for filepath in files:
            count = guard_file(filepath)
            if count > 0:
                total_modified += 1
                total_guarded += count
                print(f"Guarded {count} include(s) in {filepath}")

    print(
        f"Applied include guards: modified {total_modified} file(s), "
        f"guarded {total_guarded} include(s)."
    )


if __name__ == "__main__":
    main()
