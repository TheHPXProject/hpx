#!/usr/bin/env python3
#
# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""
Keeps the list of CMake functions in .cmake-format.py complete.

cmake-format only knows the keywords of the functions that the
additional_commands of its configuration list. For other functions it can't
tell keywords from values, and puts each argument on a line of its own, or
splits a keyword from its value.

This script reads the definitions of all functions and macros of the
repository with cmakelang's parser (the package of cmake-format), and compares
them with additional_commands:

    python3 tools/cmake_format_commands.py --check
        reports functions without an entry, entries that lack flags or
        keywords of their function, and entries of functions that the
        repository doesn't define; exits with 1 if there is any

    python3 tools/cmake_format_commands.py
        brings additional_commands up to date: adds the missing entries and
        the missing flags and keywords, and removes the entries of functions
        that don't exist. Entries that don't change keep their text. Run
        cmake-format on the CMake files afterwards.

What is taken from a definition:

  - the positional parameters, and whether it takes more arguments (it uses
    ARGN, ARGV or ARGC, or cmake_parse_arguments);
  - the options (flags), one-value and multi-value keywords given to
    cmake_parse_arguments, in both of its forms. A variable among them stands
    for every value that set() or list(APPEND) gives it in the function before
    the call;
  - the flags and keywords of the functions of the repository to which it
    passes ${ARGN} on, as add_hpx_unit_test does to add_hpx_test.

A function defined more than once, in the branches of an if, gets one entry
for all of its definitions. The body of a function defined in another one
belongs to that function, not to the outer one.

The number of positional arguments of an existing entry is left as it is, as
it may have been chosen by hand; only flags and keywords are added.
"""

import argparse
import contextlib
import io
import os
import pprint
import re
import subprocess
import sys
import tokenize

try:
    from cmakelang import lex
    from cmakelang.parse import parse
except ImportError:
    sys.exit(
        "cmake_format_commands.py needs cmakelang, the package of cmake-format: "
        "pip install cmakelang"
    )


# The tokens that make up arguments; the others are whitespace, comments and
# parentheses
ARGUMENT_TOKENS = {
    lex.TokenType.WORD,
    lex.TokenType.UNQUOTED_LITERAL,
    lex.TokenType.QUOTED_LITERAL,
    lex.TokenType.BRACKET_ARGUMENT,
    lex.TokenType.DEREF,
    lex.TokenType.NUMBER,
    lex.TokenType.ATWORD,
}

IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
DEREFERENCE = re.compile(r"\$\{(\w+)\}")

# A function that refers to one of these takes more arguments than it names
VARIADIC = re.compile(r"\$\{ARG(N|C|V\d*)\}|^ARG(N|C|V\d*)$")


###############################################################################
# Reading CMake files


def leaves(node):
    """The tokens below a node of the parse tree, in order."""
    if isinstance(node, lex.Token):
        yield node
        return
    for child in getattr(node, "children", []):
        yield from leaves(child)


def arguments(statement):
    """The arguments of a statement, as written. Tokens that touch each other
    (foo${bar}) are one argument."""
    result = []
    joined = False
    for token in leaves(statement.argtree):
        if token.type in ARGUMENT_TOKENS:
            if joined:
                result[-1] += token.spelling
            else:
                result.append(token.spelling)
            joined = True
        else:
            joined = False
    return result


def statements(node):
    """The statements below a node, in order, those of nested blocks
    (if, foreach, ...) included."""
    for child in getattr(node, "children", []):
        if type(child).__name__ == "StatementNode":
            yield child
        elif hasattr(child, "children"):
            yield from statements(child)


def is_definition(block):
    """Whether a block (a FlowControlNode) defines a function or macro."""
    first = next(statements(block), None)
    return first is not None and first.get_funname().lower() in (
        "function",
        "macro",
    )


def body_statements(node):
    """The statements below a node, in order, those of nested blocks included,
    but not those of the functions and macros defined in it: they run only
    when those are called."""
    for child in getattr(node, "children", []):
        if type(child).__name__ == "StatementNode":
            yield child
        elif type(child).__name__ == "FlowControlNode" and is_definition(child):
            continue
        elif hasattr(child, "children"):
            yield from body_statements(child)


def unquote(argument):
    """The text of an argument without its quotes or brackets."""
    if len(argument) >= 2 and argument[0] == '"' and argument[-1] == '"':
        return argument[1:-1]
    bracket = re.fullmatch(r"\[(=*)\[(.*)\]\1\]", argument, re.S)
    if bracket:
        return bracket.group(2)
    return argument


class Definition:
    """A function or macro of the repository."""

    def __init__(self, name, params, body, path):
        self.name = name
        self.params = params
        self.body = body  # its statements, in order
        self.path = path


def find_definitions(root, paths):
    """All function and macro definitions in the given files, by name in lower
    case (CMake's names don't depend on case): for each name, the list of its
    definitions, as one may be defined in each branch of an if."""
    definitions = {}

    def visit(node, path):
        for child in getattr(node, "children", []):
            if type(child).__name__ != "FlowControlNode":
                if hasattr(child, "children"):
                    visit(child, path)
                continue

            # A block: its first statement says what it is
            if is_definition(child):
                first = next(statements(child))
                args = [unquote(a) for a in arguments(first)]
                if args:
                    body = [
                        s for s in body_statements(child)
                        if s is not first and s.get_funname().lower()
                        not in ("endfunction", "endmacro")
                    ]
                    definitions.setdefault(args[0].lower(), []).append(
                        Definition(args[0].lower(), args[1:], body, path)
                    )

            # functions may be defined in blocks, also in other functions
            visit(child, path)

    for path in paths:
        with open(os.path.join(root, path), encoding="utf-8") as f:
            text = f.read()
        try:
            tree = parse(lex.tokenize(text))
        except Exception as e:  # cmakelang raises various errors
            raise SystemExit(f"{path}: can't parse it: {e}")
        visit(tree, path)

    return definitions


###############################################################################
# Signatures


def words(argument, variables):
    """The words that an argument of cmake_parse_arguments stands for: a list
    separated by ';', in which ${var} is replaced by every value the variable
    may have."""
    result = []
    for part in unquote(argument).split(";"):
        dereference = DEREFERENCE.fullmatch(part)
        if dereference:
            result += variables.get(dereference.group(1), [])
        elif IDENTIFIER.fullmatch(part):
            result.append(part)
    return result


def own_signature(definition):
    """The flags and keywords that a definition parses itself, and whether it
    takes more arguments than it names."""
    variables = {}  # name -> its words, in the order they were seen
    flags, kwargs = [], {}
    variadic = False

    def assign(name, values):
        # every value a variable may have: set() in branches of an if adds to
        # it instead of replacing it
        known = variables.setdefault(name, [])
        for value in values:
            for word in words(value, variables):
                if word not in known:
                    known.append(word)

    for statement in definition.body:
        command = statement.get_funname().lower()
        args = arguments(statement)
        if any(VARIADIC.search(a) for a in args):
            variadic = True

        if command == "set" and args:
            values = []
            for value in args[1:]:
                if value in ("PARENT_SCOPE", "CACHE"):
                    break
                values.append(value)
            assign(args[0], values)
        elif command == "list" and len(args) >= 2 and args[0] in (
            "APPEND",
            "PREPEND",
        ):
            assign(args[1], args[2:])
        elif command == "cmake_parse_arguments":
            if args and args[0] == "PARSE_ARGV":
                args = args[2:]
            if len(args) < 4:
                continue
            variadic = True
            for word in words(args[1], variables):
                if word not in flags:
                    flags.append(word)
            merge_kwargs(kwargs, {w: 1 for w in words(args[2], variables)})
            merge_kwargs(kwargs, {w: "+" for w in words(args[3], variables)})

    return flags, kwargs, variadic


def merge_kwargs(kwargs, more):
    """Adds the keywords of more to kwargs. If the two disagree, a list ('+')
    wins: it fits a single value too, a single value doesn't fit a list."""
    for k, v in more.items():
        kwargs[k] = "+" if v == "+" else kwargs.get(k, v)


def combined_signature(variants):
    """The flags and keywords of all definitions of a name together: an entry
    has to fit each of them."""
    flags, kwargs, variadic = [], {}, False
    for definition in variants:
        more_flags, more_kwargs, more_variadic = own_signature(definition)
        flags += [f for f in more_flags if f not in flags]
        merge_kwargs(kwargs, more_kwargs)
        variadic = variadic or more_variadic
    return flags, kwargs, variadic


def signatures(definitions):
    """The entry for additional_commands of each name."""
    own = {name: combined_signature(v) for name, v in definitions.items()}

    def keywords(name, seen):
        """The flags and keywords of a function, with those of the functions
        that it passes ${ARGN} on to."""
        flags, kwargs, _ = own[name]
        flags, kwargs = list(flags), dict(kwargs)
        body = [s for d in definitions[name] for s in d.body]
        for statement in body:
            callee = statement.get_funname().lower()
            if callee in definitions and callee not in seen and any(
                "${ARGN}" in a for a in arguments(statement)
            ):
                more_flags, more_kwargs = keywords(callee, seen | {callee})
                flags += [f for f in more_flags if f not in flags]
                merge_kwargs(kwargs, more_kwargs)
        return flags, kwargs

    result = {}
    for name in sorted(definitions):
        flags, kwargs = keywords(name, {name})
        n = max(len(d.params) for d in definitions[name])
        nargs = (f"{n}+" if n else "*") if own[name][2] else n
        entry = {"pargs": {"nargs": nargs}}
        if flags:
            entry["pargs"]["flags"] = flags
        if kwargs:
            entry["kwargs"] = kwargs
        result[name] = entry
    return result


###############################################################################
# The configuration


def read_commands(config_path):
    """additional_commands of a .cmake-format.py, by running it as cmake-format
    does: with section() as a no-op, and __file__ set. Only the file's own
    entries count, not those of the files it includes: another repository's
    configuration includes HPX's and lists only its own functions."""
    scope = {
        "section": lambda name: contextlib.nullcontext(),
        "__file__": os.path.abspath(config_path),
    }
    with open(config_path, encoding="utf-8") as f:
        exec(f.read(), scope)
    return scope.get("additional_commands", {})


def compare(listed, wanted):
    """What differs: functions without an entry, entries that lack flags or
    keywords, entries of functions that don't exist."""
    by_lower = {name.lower(): name for name in listed}
    missing = sorted(n for n in wanted if n not in by_lower)
    stale = sorted(name for low, name in by_lower.items() if low not in wanted)

    lacking = {}
    for low, name in sorted(by_lower.items()):
        if low not in wanted:
            continue
        entry = listed[name] or {}
        flags = (entry.get("pargs") or {}).get("flags", [])
        kwargs = entry.get("kwargs") or {}
        sig = wanted[low]
        new_flags = [f for f in sig["pargs"].get("flags", [])
                     if f not in flags and f not in kwargs]
        new_kwargs = {k: v for k, v in sig.get("kwargs", {}).items()
                      if k not in kwargs and k not in flags}
        if new_flags or new_kwargs:
            lacking[name] = (new_flags, new_kwargs)
    return missing, lacking, stale


def render(name, entry):
    """An entry as text, indented as in .cmake-format.py."""
    lines = pprint.pformat(entry, indent=1, width=72, sort_dicts=False)
    pad = " " * (len(name) + 8)
    return "    '%s': %s" % (name, ("\n" + pad).join(lines.split("\n")))


def with_separator(entry):
    """The text of an entry with a comma after its last token: ahead of a
    comment that ends it, which the comma would otherwise land in."""
    last = None
    for token in tokenize.generate_tokens(io.StringIO(entry).readline):
        if token.type not in (tokenize.COMMENT, tokenize.NL, tokenize.NEWLINE,
                              tokenize.INDENT, tokenize.DEDENT,
                              tokenize.ENDMARKER):
            last = token
    if last is None or last.string == ",":
        return entry
    lines = entry.splitlines(keepends=True)
    at = sum(len(line) for line in lines[:last.end[0] - 1]) + last.end[1]
    return entry[:at] + "," + entry[at:]


def update(config_path, listed, wanted, missing, lacking, stale):
    """Writes the new additional_commands into the file. Entries that don't
    change keep their text; new ones come last, in alphabetical order."""
    with open(config_path, encoding="utf-8") as f:
        text = f.read()

    opening = re.search(r"^  additional_commands = \{\n", text, re.M)
    if not opening:
        raise SystemExit(
            f"{config_path}: no line '  additional_commands = {{' to update"
        )
    start = opening.end()
    end = text.index("\n  }\n", start)
    body = text[start:end]

    # the text of each entry: from its name, in single or double quotes at an
    # indentation of 3 or 4 (pprint's and the hand-written one), to the next one.
    # The keys inside the entries are indented more.
    heads = list(re.finditer(
        r"^ {3,4}(['\"])([A-Za-z_0-9]+)\1\s*:", body, re.M))
    spans = {}
    for i, head in enumerate(heads):
        stop = heads[i + 1].start() if i + 1 != len(heads) else len(body)
        spans[head.group(2)] = body[head.start():stop].rstrip()

    # an entry whose text isn't found would be lost in the rewrite
    unfound = sorted(name for name in listed if name not in spans)
    if unfound:
        raise SystemExit(
            f"{config_path}: can't find the text of the entries "
            f"{', '.join(unfound)}; nothing is changed"
        )

    out = []
    for head in heads:
        name = head.group(2)
        if name in stale:
            continue
        if name not in lacking:
            out.append(spans[name])
            continue
        entry = listed[name]
        new_flags, new_kwargs = lacking[name]
        pargs = entry.setdefault("pargs", {})
        if new_flags:
            pargs["flags"] = list(pargs.get("flags", [])) + new_flags
        if new_kwargs:
            entry["kwargs"] = {**(entry.get("kwargs") or {}), **new_kwargs}
        out.append(render(name, entry))

    for name in missing:
        out.append(render(name, wanted[name]))

    # a comma after each entry but the last, ahead of its comments; and only
    # a configuration that still compiles is written
    new_text = (text[:start] +
                "\n".join([with_separator(e) for e in out[:-1]] + out[-1:]) +
                text[end:])
    try:
        compile(new_text, config_path, "exec")
    except SyntaxError as e:
        raise SystemExit(
            f"{config_path}: the updated configuration wouldn't compile "
            f"({e.msg}, line {e.lineno}); nothing is changed"
        ) from e

    with open(config_path, "w", encoding="utf-8") as f:
        f.write(new_text)


###############################################################################


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(
        description="Keeps the list of CMake functions in .cmake-format.py "
        "complete."
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="only report what differs, and exit with 1 if anything does",
    )
    parser.add_argument(
        "--root",
        default=os.path.normpath(os.path.join(here, "..")),
        help="the repository (default: the one of this script)",
    )
    parser.add_argument(
        "--config",
        help="the configuration (default: .cmake-format.py of the repository)",
    )
    args = parser.parse_args()
    config = args.config or os.path.join(args.root, ".cmake-format.py")

    # the CMake files that git knows or doesn't ignore (new ones that aren't
    # added yet), and the templates of CMake files that are installed with HPX
    # (HPXMacros.cmake.in): their functions are used by the projects that use
    # HPX
    paths = subprocess.run(
        ["git", "-C", args.root, "ls-files", "-z", "--cached", "--others",
         "--exclude-standard", "--", "*.cmake", "*.cmake.in",
         "CMakeLists.txt", "*/CMakeLists.txt"],
        capture_output=True, text=True, check=True,
    ).stdout.split("\0")
    paths = [p for p in paths if p]

    definitions = find_definitions(args.root, paths)
    wanted = signatures(definitions)
    listed = read_commands(config)
    missing, lacking, stale = compare(listed, wanted)

    for name in missing:
        print(f"no entry for {name} ({definitions[name][0].path})")
    for name, (flags, kwargs) in lacking.items():
        print(f"{name} lacks {', '.join(flags + sorted(kwargs))}")
    for name in stale:
        print(f"{name} has an entry, but isn't defined")

    if not (missing or lacking or stale):
        print(f"all {len(wanted)} functions and macros are in "
              f"{os.path.relpath(config)}")
        return 0

    if args.check:
        # the command that updates it: this one, without --check
        command = " ".join(
            ["python3", os.path.relpath(sys.argv[0])]
            + [a for a in sys.argv[1:] if a != "--check"]
        )
        print(f"\n{os.path.relpath(config)} isn't complete; '{command}' "
              "updates it")
        return 1

    update(config, listed, wanted, missing, lacking, stale)
    print(f"\nupdated {os.path.relpath(config)}; run cmake-format on the "
          "CMake files now")
    return 0


if __name__ == "__main__":
    sys.exit(main())
