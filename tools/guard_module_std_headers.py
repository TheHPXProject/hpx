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
import tempfile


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


def scan_logical_lines(lines):
    """Scan physical lines into spliced logical lines and comment metadata.

    Performs C++ phase-2 line splicing outside raw strings so split comment
    delimiters (e.g. ``/\\`` + ``*``) and spliced directives (e.g. ``#if \\`` +
    ``0``) are recognized while preserving physical line indices and exact
    block-comment opener/closer positions.
    """
    n_lines = len(lines)
    starts_in_block_comment = [False] * n_lines
    ends_in_block_comment = [False] * n_lines
    ends_in_line_comment = [False] * n_lines
    # For each physical line ending inside a block comment, record (line, col)
    # of its opening /* delimiter.
    open_pos_at_line_end = [None] * n_lines
    # For each physical line that closes a spanning block comment, record the
    # column immediately after the closing */ delimiter.
    close_col_on_line = [None] * n_lines
    logical_lines = []

    in_block_comment = False
    in_line_comment = False
    in_raw_string = False
    raw_delimiter = ""
    current_open_pos = None

    def next_token(li, ci):
        """Return (ch, next_li, next_ci, spliced) skipping C++ line splices."""
        line = lines[li]
        # Inside a raw string, backslashes are literal (phase 2 is reverted).
        if not in_raw_string:
            while li < n_lines:
                line = lines[li]
                rem = line[ci:]
                if rem in ("\\\n", "\\\r\n"):
                    ends_in_block_comment[li] = in_block_comment
                    ends_in_line_comment[li] = in_line_comment
                    if in_block_comment:
                        open_pos_at_line_end[li] = current_open_pos
                    li += 1
                    ci = 0
                    if li < n_lines:
                        starts_in_block_comment[li] = in_block_comment
                    continue
                break
        if li >= n_lines:
            return None, li, ci, False
        line = lines[li]
        return line[ci], li, ci, True

    li = 0
    ci = 0
    while li < n_lines:
        start_phys = li
        if ci == 0:
            starts_in_block_comment[li] = in_block_comment

        clean = []
        in_string = False
        in_char = False

        while li < n_lines:
            ch, cur_li, cur_ci, ok = next_token(li, ci)
            if not ok:
                li = cur_li
                ci = cur_ci
                break

            line = lines[cur_li]
            # End of physical (and logical) line
            if ch in ("\n", "\r"):
                # Advance past \r\n or \n
                if ch == "\r" and cur_ci + 1 < len(line) and line[cur_ci + 1] == "\n":
                    next_ci = cur_ci + 2
                else:
                    next_ci = cur_ci + 1
                ends_in_block_comment[cur_li] = in_block_comment
                if in_block_comment:
                    open_pos_at_line_end[cur_li] = current_open_pos
                if in_line_comment:
                    in_line_comment = False
                ends_in_line_comment[cur_li] = False
                end_phys = cur_li
                li = cur_li + (1 if next_ci >= len(line) else 0)
                ci = 0 if next_ci >= len(line) else next_ci
                break

            if in_line_comment:
                ci = cur_ci + 1
                li = cur_li
                continue

            if in_block_comment:
                if ch == "*":
                    ch2, li2, ci2, ok2 = next_token(cur_li, cur_ci + 1)
                    if ok2 and ch2 == "/":
                        in_block_comment = False
                        current_open_pos = None
                        if starts_in_block_comment[li2] or li2 > start_phys:
                            close_col_on_line[li2] = ci2 + 1
                        if not clean or clean[-1] != " ":
                            clean.append(" ")
                        li = li2
                        ci = ci2 + 1
                        continue
                li = cur_li
                ci = cur_ci + 1
                continue

            if in_raw_string:
                end_marker = ")" + raw_delimiter + '"'
                # Raw strings do not use line splicing, so slice directly.
                if line[cur_ci : cur_ci + len(end_marker)] == end_marker:
                    in_raw_string = False
                    raw_delimiter = ""
                    li = cur_li
                    ci = cur_ci + len(end_marker)
                else:
                    li = cur_li
                    ci = cur_ci + 1
                continue

            if in_string:
                if ch == "\\":
                    ch2, li2, ci2, ok2 = next_token(cur_li, cur_ci + 1)
                    if ok2 and ch2 not in ("\n", "\r"):
                        clean.append(ch)
                        clean.append(ch2)
                        li = li2
                        ci = ci2 + 1
                        continue
                elif ch == '"':
                    in_string = False
                clean.append(ch)
                li = cur_li
                ci = cur_ci + 1
                continue

            if in_char:
                if ch == "\\":
                    ch2, li2, ci2, ok2 = next_token(cur_li, cur_ci + 1)
                    if ok2 and ch2 not in ("\n", "\r"):
                        clean.append(ch)
                        clean.append(ch2)
                        li = li2
                        ci = ci2 + 1
                        continue
                elif ch == "'":
                    in_char = False
                clean.append(ch)
                li = cur_li
                ci = cur_ci + 1
                continue

            # Normal code state
            if ch == "/":
                ch2, li2, ci2, ok2 = next_token(cur_li, cur_ci + 1)
                if ok2 and ch2 == "*":
                    in_block_comment = True
                    current_open_pos = (cur_li, cur_ci)
                    li = li2
                    ci = ci2 + 1
                    continue
                if ok2 and ch2 == "/":
                    in_line_comment = True
                    li = li2
                    ci = ci2 + 1
                    continue

            if ch == "R":
                ch2, li2, ci2, ok2 = next_token(cur_li, cur_ci + 1)
                if ok2 and ch2 == '"':
                    paren_pos = lines[li2].find("(", ci2 + 1)
                    if paren_pos != -1:
                        raw_delimiter = lines[li2][ci2 + 1 : paren_pos]
                        in_raw_string = True
                        li = li2
                        ci = paren_pos + 1
                        continue

            if ch == '"':
                in_string = True
                clean.append(ch)
                li = cur_li
                ci = cur_ci + 1
                continue

            if ch == "'":
                next_ch, _, _, ok2 = next_token(cur_li, cur_ci + 1)
                is_digit_separator = (
                    clean
                    and (clean[-1].isalnum() or clean[-1] in "._")
                    and (ok2 and (next_ch.isalnum() or next_ch == "'"))
                )
                if not is_digit_separator:
                    in_char = True
                clean.append(ch)
                li = cur_li
                ci = cur_ci + 1
                continue

            clean.append(ch)
            li = cur_li
            ci = cur_ci + 1
        else:
            # EOF without trailing newline
            end_phys = n_lines - 1
            ends_in_block_comment[end_phys] = in_block_comment
            if in_block_comment:
                open_pos_at_line_end[end_phys] = current_open_pos
            ends_in_line_comment[end_phys] = in_line_comment

        raw_logical = "".join(lines[start_phys : end_phys + 1])
        logical_lines.append(
            (start_phys, end_phys, "".join(clean).strip(), raw_logical)
        )

    return (
        logical_lines,
        starts_in_block_comment,
        ends_in_block_comment,
        ends_in_line_comment,
        open_pos_at_line_end,
        close_col_on_line,
    )


def guard_file(filepath):
    """Apply include guards around standard library includes in filepath."""
    with open(filepath, "r", encoding="utf-8", newline="") as f:
        content = f.read()

    if not content:
        return 0

    file_eol = "\r\n" if "\r\n" in content else "\n"
    guard_open = GUARD_OPEN.replace("\n", file_eol)
    guard_close = GUARD_CLOSE.replace("\n", file_eol)
    config_inc = f"#include <hpx/config.hpp>{file_eol}{file_eol}"

    lines = content.splitlines(keepends=True)

    (
        logical_lines,
        starts_in_block_comment,
        ends_in_block_comment,
        ends_in_line_comment,
        open_pos_at_line_end,
        close_col_on_line,
    ) = scan_logical_lines(lines)

    unguarded_ranges = []
    unguarded_insert_anchor = {}
    unconditional_config_idx = None
    if_stack = []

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
        line_ending = "\r\n" if lines[end_idx].endswith("\r\n") else file_eol
        if not lines[end_idx].endswith(("\n", "\r\n")):
            lines[end_idx] += line_ending

        # If end_idx was expanded past the last include and closes a spanning
        # block comment with trailing code, split after */ outside the guard.
        if (
            end_idx > inc_end
            and end_idx > 0
            and ends_in_block_comment[end_idx - 1]
            and not ends_in_block_comment[end_idx]
            and close_col_on_line[end_idx] is not None
        ):
            close_col = close_col_on_line[end_idx]
            after = lines[end_idx][close_col:]
            if after.strip():
                lines[end_idx] = lines[end_idx][:close_col] + line_ending
                lines.insert(end_idx + 1, after.lstrip(" \t"))

        lines.insert(end_idx + 1, guard_close)

        # If start_idx was expanded before the first include and opens a
        # spanning block comment with leading code, split at recorded opener.
        if (
            start_idx < inc_start
            and start_idx + 1 < num_orig_lines
            and starts_in_block_comment[start_idx + 1]
            and not starts_in_block_comment[start_idx]
            and open_pos_at_line_end[start_idx] is not None
        ):
            open_li, open_col = open_pos_at_line_end[start_idx]
            if open_li == start_idx:
                before = lines[start_idx][:open_col]
                if before.strip():
                    open_ending = (
                        "\r\n"
                        if lines[start_idx].endswith("\r\n")
                        else file_eol
                    )
                    after_open = lines[start_idx][open_col:]
                    lines[start_idx] = before.rstrip(" \t") + open_ending
                    lines.insert(start_idx + 1, after_open)
                    start_idx += 1

        lines.insert(start_idx, guard_open)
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
        lines.insert(first_guard_anchor, config_inc)

    target_path = os.path.realpath(filepath)
    target_dir = os.path.dirname(target_path)
    st_mode = os.stat(target_path).st_mode
    tmp_path = None
    try:
        with tempfile.NamedTemporaryFile(
            "w",
            encoding="utf-8",
            newline="",
            dir=target_dir,
            delete=False,
        ) as f:
            tmp_path = f.name
            f.writelines(lines)
        os.chmod(tmp_path, st_mode)
        os.replace(tmp_path, target_path)
        tmp_path = None
    finally:
        if tmp_path is not None and os.path.exists(tmp_path):
            os.unlink(tmp_path)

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
    had_missing = False

    for target in args.targets:
        if os.path.isfile(target):
            files = [] if is_protected_header(target) else [target]
        elif os.path.isdir(target):
            include_dir = os.path.join(target, "include")
            search_dir = include_dir if os.path.isdir(include_dir) else target
            files = list(find_headers(search_dir))
        else:
            print(f"Error: target not found: {target}", file=sys.stderr)
            had_missing = True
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
    if had_missing:
        sys.exit(1)


if __name__ == "__main__":
    main()
