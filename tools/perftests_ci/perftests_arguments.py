#!/usr/bin/env python3
#
# Copyright (c) 2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Writes the arguments the performance tests ran with, for the runs of the
# performance history: one CSV row per benchmark and change of its settings
# (the first run with them), as they change rarely. The runs don't record
# them, so they are read from the HPX tree at the run's commit, as the CI ran
# them (see add_hpx_performance_report_test in cmake/HPX_AddTest.cmake):
#
#   - the <benchmark>_perftest_PARAMETERS of the CMakeLists.txt next to the
#     benchmark's source: the threads (THREADS_PER_LOCALITY), the localities
#     (LOCALITIES), how often the benchmark is run (N_EXECUTIONS, else the
#     default of HPX_AddTest.cmake), and the arguments passed on to it;
#   - the command line options the benchmark declares with
#     program_options default values, overridden by those arguments.
#
# The runs and their benchmarks are taken from the time line (timeline-csv/,
# split by month, or a single file, see perftests_history.py), the commits
# from a git repository of HPX that has them (only the commits, trees and the
# few files read are needed). The CSV
# has the columns of arguments.csv in the data repository: the settings of a
# row hold from its commit (first_parent_count) on, until the next row of the
# benchmark. upload_history.sh extends it with the changes of every new run
# (using --known, --run and --no-header), perftests_timeline.py shows them
# with the graphs. A run a backfill adds before runs already known that
# changes the settings gets a second row at the next run, with the settings
# of before. The exit code is 1 if a commit could not be read.
#
# Usage: perftests_arguments.py <HPX git repository> <time line>
#            [--known <arguments.csv>] [--run <directory>] [--no-header]
#            [--output <file.csv>]
#        perftests_arguments.py --header-only

import argparse
import csv
import re
import subprocess
import sys

from perftests_history import read_timeline_rows

# a row per benchmark and change of its settings: the settings hold from the
# commit (first_parent_count) of the row on, until the next row of the
# benchmark
COLUMNS = ['benchmark', 'commit', 'first_parent_count', 'pull_request',
    'threads', 'localities', 'executions', 'arguments', 'hpx_options']
SETTINGS = ['threads', 'localities', 'executions', 'arguments', 'hpx_options']

DEFAULT_EXECUTIONS = '30'


class Tree:
    """The files of one commit of the HPX repository."""

    def __init__(self, repo, commit):
        self.repo = repo
        self.commit = commit
        self.cache = {}
        out = subprocess.run(
            ['git', '-C', repo, 'ls-tree', '-r', '--name-only', commit, '--',
                'libs', 'tests', 'components'],
            check=True, capture_output=True, text=True).stdout
        self.paths = out.splitlines()

    def read(self, path):
        if path not in self.cache:
            result = subprocess.run(
                ['git', '-C', self.repo, 'show', f'{self.commit}:{path}'],
                capture_output=True, text=True)
            self.cache[path] = result.stdout if result.returncode == 0 \
                else None
        return self.cache[path]

    def source_of(self, benchmark):
        """The source of a performance test, by the name of its target."""
        name = f'/{benchmark}.cpp'
        for path in self.paths:
            if path.endswith(name) and '/performance/' in f'/{path}':
                return path
        return None


def balanced(text, start):
    """The text from start (just after an opening parenthesis) to its closing
    parenthesis, skipping strings."""
    depth = 1
    i = start
    while i < len(text):
        c = text[i]
        if c == '"':
            i += 1
            while i < len(text) and text[i] != '"':
                i += 2 if text[i] == '\\' else 1
        elif c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
            if depth == 0:
                return text[start:i]
        i += 1
    return text[start:]


def strip_comments(text):
    text = re.sub(r'/\*.*?\*/', ' ', text, flags=re.S)
    return re.sub(r'//[^\n]*', ' ', text)


def resolve(expression, source):
    """A default value as written; an identifier is replaced by its literal
    initializer if the source has one."""
    expression = ' '.join(expression.split())
    if re.fullmatch(r'\(?std::numeric_limits<[^>]*>::max\)?\(\)',
            expression):
        return 'max'
    if re.fullmatch(r'"[^"]*"', expression):
        return expression[1:-1]
    m = re.fullmatch(r'std::string\("([^"]*)"\)', expression)
    if m:
        return m.group(1)
    if re.fullmatch(r'[A-Za-z_]\w*', expression):
        m = re.search(r'\b' + expression +
            r'\s*(?:=\s*([^;,{}]+?)|\{\s*([^;{}]+?)\s*\})\s*[;,]', source)
        if m:
            value = (m.group(1) or m.group(2)).strip()
            if re.fullmatch(r'[\w.+\-*/ <>()\'"]+', value):
                return resolve(value, '')
    return expression


def declared_options(source):
    """The command line options the benchmark declares with their default
    values, in their order."""
    source = strip_comments(source)
    options = {}
    for m in re.finditer(r'add_options\s*\(\s*\)', source):
        # the chain of option declarations up to the end of the statement
        end = m.end()
        depth = 0
        while end < len(source):
            c = source[end]
            if c == '"':
                end += 1
                while end < len(source) and source[end] != '"':
                    end += 2 if source[end] == '\\' else 1
            elif c == '(':
                depth += 1
            elif c == ')':
                depth -= 1
            elif c == ';' and depth == 0:
                break
            end += 1
        chain = source[m.end():end]
        starts = list(re.finditer(r'\(\s*"([A-Za-z0-9_\-]+)"\s*,', chain))
        for i, start in enumerate(starts):
            stop = starts[i + 1].start() if i + 1 < len(starts) else len(chain)
            segment = chain[start.end():stop]
            d = re.search(r'default_value\s*\(', segment)
            if d:
                options[start.group(1)] = resolve(
                    balanced(segment, d.end()), source)
    return options


def cmake_tokens(text):
    return [t[1:-1] if t.startswith('"') else t
        for t in re.findall(r'"[^"]*"|[^\s"]+', text)]


def perftest_parameters(cmake, benchmark):
    """The tokens of set(<benchmark>_perftest_PARAMETERS ...), none if the
    CMakeLists.txt doesn't set them."""
    if cmake is None:
        return []
    cmake = re.sub(r'#[^\n]*', ' ', cmake)
    m = re.search(r'\bset\s*\(\s*' + re.escape(benchmark) +
        r'_perftest_PARAMETERS\b', cmake)
    if not m:
        return []
    return cmake_tokens(balanced(cmake, m.end()))


def default_executions(tree):
    text = tree.read('cmake/HPX_AddTest.cmake') or ''
    m = re.search(r'set\(n_executions\s+(\d+)\)', text)
    return m.group(1) if m else DEFAULT_EXECUTIONS


def arguments_of(tree, benchmark):
    """The settings of a benchmark at a commit (a row without its commit)."""
    row = {'benchmark': benchmark, 'threads': '', 'localities': '',
        'executions': default_executions(tree), 'arguments': '',
        'hpx_options': ''}
    path = tree.source_of(benchmark)
    if path is None:
        return row
    options = declared_options(tree.read(path) or '')
    tokens = perftest_parameters(
        tree.read(path.rsplit('/', 1)[0] + '/CMakeLists.txt'), benchmark)
    hpx_options = []
    keys = {'THREADS_PER_LOCALITY': 'threads', 'LOCALITIES': 'localities',
        'N_EXECUTIONS': 'executions'}
    i = 0
    while i < len(tokens):
        token = tokens[i]
        if token in keys and i + 1 < len(tokens):
            row[keys[token]] = tokens[i + 1]
            i += 2
            continue
        if token.startswith('--hpx:'):
            hpx_options.append(token[2:])
        elif token.startswith('--'):
            # an option given without a value is a flag
            name, equals, value = token[2:].partition('=')
            options[name] = value if equals else None
        i += 1
    row['arguments'] = ' '.join(k if v is None else f'{k}={v}'
        for k, v in options.items())
    row['hpx_options'] = ' '.join(hpx_options)
    return row


def same(a, b):
    return all(a.get(k, '') == b.get(k, '') for k in SETTINGS)


def main():
    parser = argparse.ArgumentParser(
        description='arguments of the performance tests of the history')
    parser.add_argument('repository', nargs='?', help='git repository of HPX')
    parser.add_argument('timeline', nargs='?',
        help='time line of the history (directory split by month or file)')
    parser.add_argument('--header-only', action='store_true',
        help='only write the header of the CSV')
    parser.add_argument('--known', default=None,
        help='arguments.csv so far: only the changes since are written')
    parser.add_argument('--run', default=None,
        help='only the run in this directory (relative to the repository)')
    parser.add_argument('--no-header', action='store_true')
    parser.add_argument('--output', default=None)
    args = parser.parse_args()
    if args.header_only:
        csv.DictWriter(sys.stdout, fieldnames=COLUMNS,
            lineterminator='\n').writeheader()
        return 0
    if not args.repository or not args.timeline:
        parser.error('the repository and the time line are needed')

    # the runs in the order of their commits, with their benchmarks, and the
    # commits of all runs of each benchmark
    runs = {}
    commits = {}
    for r in read_timeline_rows(args.timeline):
        commits.setdefault(r['benchmark'], {})[
            int(r['first_parent_count'])] = r
        if args.run and r['directory'] != args.run.rstrip('/'):
            continue
        run = runs.setdefault(r['directory'], {
            'commit': r['commit'], 'pull_request': r['pull_request'],
            'first_parent_count': int(r['first_parent_count']),
            'run_started': r['run_started'], 'benchmarks': set()})
        run['benchmarks'].add(r['benchmark'])

    # the changes known so far, by benchmark
    changes = {}
    if args.known:
        try:
            with open(args.known, newline='') as f:
                for r in csv.DictReader(f):
                    changes.setdefault(r['benchmark'], []).append(r)
        except OSError:
            pass

    def in_effect(benchmark, first_parent_count):
        """The settings of a benchmark at a commit: the last change at or
        before it."""
        before = [r for r in changes.get(benchmark, [])
            if int(r['first_parent_count']) <= first_parent_count]
        return max(before, key=lambda r: int(r['first_parent_count']),
            default=None)

    def restored(benchmark, first_parent_count):
        """A run added (with --run) before runs already known, by a backfill,
        changes the settings of those up to the next change: the row giving
        the later runs their settings back, if they differ."""
        if not args.run:
            return None
        later = sorted(n for n in commits.get(benchmark, {})
            if n > first_parent_count)
        if not later:
            return None
        current = in_effect(benchmark, later[0])
        if current is None or \
                int(current['first_parent_count']) > first_parent_count:
            return None
        r = commits[benchmark][later[0]]
        return {**current, 'commit': r['commit'],
            'first_parent_count': later[0],
            'pull_request': r['pull_request']}

    status = 0
    out = open(args.output, 'w', newline='') if args.output else sys.stdout
    writer = csv.DictWriter(out, fieldnames=COLUMNS, lineterminator='\n')
    if not args.no_header:
        writer.writeheader()
    for directory, run in sorted(runs.items(), key=lambda item: (
            item[1]['first_parent_count'], item[1]['run_started'])):
        try:
            tree = Tree(args.repository, run['commit'])
        except subprocess.CalledProcessError:
            print(f"Skipping {directory}: commit {run['commit']} not found",
                file=sys.stderr)
            status = 1
            continue
        for benchmark in sorted(run['benchmarks']):
            row = {'commit': run['commit'],
                'first_parent_count': run['first_parent_count'],
                'pull_request': run['pull_request'],
                **arguments_of(tree, benchmark)}
            current = in_effect(benchmark, run['first_parent_count'])
            if current is not None and same(current, row):
                continue
            restore = restored(benchmark, run['first_parent_count'])
            for r in [row] + ([restore] if restore and not same(restore, row)
                    else []):
                writer.writerow({k: r[k] for k in COLUMNS})
                changes.setdefault(benchmark, []).append(
                    {k: str(v) for k, v in r.items()})
    if args.output:
        out.close()
    return status


if __name__ == '__main__':
    sys.exit(main())
