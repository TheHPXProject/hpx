#!/usr/bin/env python3
# Copyright (c) 2027 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# ## Synopsis
# ```
# usage: inspect_to_summary.py <report.html>
#
# Show the problems an html report of inspect lists on GitHub: as a table on the
# page of the workflow run (GITHUB_STEP_SUMMARY) and as annotations at the lines
# of a pull request (workflow commands on stdout).
# ```

import html
import os
import re
import sys
from collections import namedtuple
from urllib.parse import quote

Problem = namedtuple('Problem', 'filename message lines')

# GitHub refuses summaries of more than 1 MiB, leave some space for other text
MAX_BYTES = 1000 * 1000

# inspect encodes the special characters of the file name, also its colons
FILE = re.compile(r'^/?([^<>]+?):(?: |(?=<br>))(.*)$')
SEPARATOR = re.compile(r'<wbr>, |<br>')
KEY = re.compile(r'^\s+(\*[^*]+\*) (.*)<br>$', re.MULTILINE)
# "... on line 7, ..." or "(line 7)"
ONE_LINE = re.compile(r'(?:\bon|\() ?line (\d+)')
# These findings end with a list of lines, "*Tabs*5, 7". Other messages may end
# with a number that isn't a line.
LINE_LIST = re.compile(r'^(\*Tabs\*|\*Endline Whitespace\*|\*Line length limit\*|'
                       r'.*Unnamed namespace):? ?(\d+(?:, \d+)*)$')
TAG = re.compile(r'</?\w+[^>]*>')


def parse_report(text):
    # the report explains its abbreviations, "*C* missing copyright notice"
    keys = {key: html.unescape(text) for key, text in KEY.findall(text)}

    # the problems are listed in <pre> blocks, one line for each file
    problems = []
    for block in re.findall(r'<pre>(.*?)</pre>', text, re.DOTALL):
        for entry in block.splitlines():
            match = FILE.match(entry)
            if not match:
                continue
            filename = html.unescape(match.group(1))
            for part in SEPARATOR.split(match.group(2)):
                message = html.unescape(TAG.sub('', part))
                message = message.replace('\xa0', ' ').strip()
                lines = [int(line) for line in ONE_LINE.findall(message)[:1]]
                line_list = LINE_LIST.search(message)
                if line_list and not lines:
                    message = line_list.group(1)
                    lines = [int(n) for n in line_list.group(2).split(', ')]
                if message in keys:
                    message += ' ' + keys[message]
                if message:
                    problems.append(Problem(filename, message, lines))
    return problems


def annotation(problem):
    def escape(value):
        return (value.replace('%', '%25').replace('\r', '%0D')
                .replace('\n', '%0A'))

    def escape_property(value):
        return escape(value).replace(':', '%3A').replace(',', '%2C')

    location = 'file=' + escape_property(problem.filename)
    if problem.lines:
        location += ',line={}'.format(problem.lines[0])
    return '::error {},title=inspect::{}'.format(
        location, escape(problem.message))


def summary(problems, blob_url=None):
    if not problems:
        return '### inspect: no problems\n'

    def escape(value):
        return (html.escape(value, quote=False).replace('|', '&#124;')
                .replace('*', '&#42;').replace('_', '&#95;'))

    def link(filename, line):
        if blob_url is None:
            return str(line)
        return '[{}]({}/{}#L{})'.format(
            line, blob_url, quote(filename), line)

    rows = [
        '### inspect: {} problem{}'.format(
            len(problems), '' if len(problems) == 1 else 's'),
        '',
        '| File | Problem | Lines |',
        '| --- | --- | --- |',
    ]
    size = 0
    for index, problem in enumerate(problems):
        row = '| {} | {} | {} |'.format(
            escape(problem.filename), escape(problem.message),
            ', '.join(link(problem.filename, line)
                      for line in problem.lines[:20]))
        size += len(row.encode('utf-8')) + 1
        if size > MAX_BYTES:
            rows += ['', 'The report lists {} more.'.format(
                len(problems) - index)]
            break
        rows.append(row)
    return '\n'.join(rows) + '\n'


def main():
    if len(sys.argv) != 2:
        sys.exit('usage: inspect_to_summary.py <report.html>')

    with open(sys.argv[1], encoding='utf-8', errors='replace') as report:
        problems = parse_report(report.read())

    for problem in problems:
        print(annotation(problem))

    blob_url = None
    if 'GITHUB_REPOSITORY' in os.environ and 'GITHUB_SHA' in os.environ:
        blob_url = '{}/{}/blob/{}'.format(
            os.environ.get('GITHUB_SERVER_URL', 'https://github.com'),
            os.environ['GITHUB_REPOSITORY'], os.environ['GITHUB_SHA'])

    target = os.environ.get('GITHUB_STEP_SUMMARY')
    if target:
        with open(target, 'a', encoding='utf-8') as out:
            out.write(summary(problems, blob_url))
    else:
        sys.stdout.write(summary(problems, blob_url))


if __name__ == '__main__':
    main()
