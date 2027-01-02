# Copyright (c) 2027 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import unittest

from inspect_to_summary import Problem, annotation, parse_report, summary

REPORT = '''<h2>Details</h2>
  *Tabs* tabs in file<br>
  *C* missing copyright notice<br>
<h3><a name="libs">libs</a></h3>
<pre>
/libs/a.cpp: *Tabs*<a href = "https://x/libs/a.cpp#L5">5</a>, \
<a href = "https://x/libs/a.cpp#L7">7</a><wbr>, \
<a href = "https://x/libs/a.cpp">*C*</a><wbr>, *END* no newline, at the end
/libs/b.cpp:<br>&nbsp;&nbsp;&nbsp; Non-ASCII: (line \
<a href = "https://x/libs#L3">3</a>) </pre>
'''


class TestInspectSummary(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(
            [tuple(p) for p in parse_report(REPORT)],
            [('libs/a.cpp', '*Tabs* tabs in file', [5, 7]),
             ('libs/a.cpp', '*C* missing copyright notice', []),
             ('libs/a.cpp', '*END* no newline, at the end', []),
             ('libs/b.cpp', 'Non-ASCII: (line 3)', [3])])

    def test_number_that_is_no_line(self):
        problem, = parse_report(
            '<pre>\n/a.cpp: <a href = "https://x/a.cpp">*N*</a> path will '
            'exceed 207 characters, and this exceeds ISO 9660:1999 limit of '
            '207</pre>')
        self.assertEqual(problem.lines, [])
        self.assertTrue(problem.message.endswith('limit of 207'))

    def test_findings_without_marker(self):
        link = '<a href = "https://x/a.cpp#L{0}">{0}</a>'
        problems = parse_report(
            '<pre>\n/a.cpp: C-style assert macro on line ' + link.format(5) +
            '<wbr>, C-style assert macro on line ' + link.format(7) +
            '<wbr>, Unnamed namespace' + link.format(3) +
            '<wbr>, Unnamed namespace' + link.format(9) +
            '<wbr>, unguarded #include (map) on line ' + link.format(2) +
            '</pre>')
        self.assertEqual(
            [tuple(p) for p in problems],
            [('a.cpp', 'C-style assert macro on line 5', [5]),
             ('a.cpp', 'C-style assert macro on line 7', [7]),
             ('a.cpp', 'Unnamed namespace', [3]),
             ('a.cpp', 'Unnamed namespace', [9]),
             ('a.cpp', 'unguarded #include (map) on line 2', [2])])

    def test_special_characters_in_filename(self):
        for encoded, name in [('a&lt;b&gt;.cpp', 'a<b>.cpp'),
                              ('a&#58; b.cpp', 'a: b.cpp'),
                              ('a&amp;lt;.cpp', 'a&lt;.cpp')]:
            with self.subTest(name=name):
                problem, = parse_report(
                    '<pre>\n/libs/' + encoded + ': <a href = "https://x/libs/' +
                    encoded + '">*N*</a> file or directory name contains '
                    'unacceptable character</pre>')
                self.assertEqual(problem.filename, 'libs/' + name)
                self.assertTrue(problem.message.startswith('*N* file'))

    def test_annotation(self):
        problems = parse_report(REPORT)
        self.assertEqual(annotation(problems[0]),
                         '::error file=libs/a.cpp,line=5,title=inspect::'
                         '*Tabs* tabs in file')
        self.assertEqual(annotation(problems[1]),
                         '::error file=libs/a.cpp,title=inspect::'
                         '*C* missing copyright notice')

    def test_summary(self):
        text = summary(parse_report(REPORT), 'https://x')
        self.assertIn('4 problems', text)
        self.assertIn('[7](https://x/libs/a.cpp#L7)', text)
        self.assertIn('no problems', summary([]))

    def test_large_summary(self):
        problems = [Problem('a' * 100, '*Tabs*', list(range(20)))] * 2000
        text = summary(problems, 'https://x')
        self.assertLess(len(text.encode('utf-8')), 1024 * 1024)
        self.assertRegex(text, r'The report lists \d+ more\.\n$')


if __name__ == '__main__':
    unittest.main()
