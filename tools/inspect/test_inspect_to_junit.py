# Copyright (c) 2026 Ishan Kale
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import unittest
from io import StringIO

from inspect_to_junit import convert


class TestInspectReport(unittest.TestCase):
    def test_linked_check_names(self):
        log = ('a.hpp: <a href = "a.hpp">*SPDX-Lic*</a>, '
               '<a href = "a.hpp">*PRAGMA-ONCE*</a>\n'
               'b.cpp: *a* on line <a href = "b.cpp#L3">3</a>\n')
        failures = convert(StringIO(log)).getElementsByTagName('failure')
        self.assertEqual(
            [(f.getAttribute('file'), f.getAttribute('message')) for f in failures],
            [('a.hpp', '*SPDX-Lic*'), ('a.hpp', '*PRAGMA-ONCE*'),
             ('b.cpp', '*a* on line 3')])

    def test_html_details_without_check_names(self):
        br = '<br>&nbsp;&nbsp;&nbsp; '
        log = ('Run Date: today\n<pre>\n'
               'a.hpp: *SPDX-Lic*' + br + 'Non-ASCII: (line 7) ' + br +
               'Windows macro clash: max(line <a href="a.hpp#L9">9</a>) \n'
               'b.cpp:' + br + 'Non-ASCII: (line 5) \n'
               'c.cpp: C-style assert macro on line <a href="c.cpp#L3">3</a>\n'
               'd.hpp: Unnamed namespace12\n</pre>\n'
               'Totals: 6 problems reported\n')
        failures = convert(StringIO(log)).getElementsByTagName('failure')
        self.assertEqual(
            [(f.getAttribute('file'), f.getAttribute('message')) for f in failures],
            [('a.hpp', '*SPDX-Lic*'), ('a.hpp', 'Non-ASCII: (line 7)'),
             ('a.hpp', 'Windows macro clash: max(line 9)'),
             ('b.cpp', 'Non-ASCII: (line 5)'),
             ('c.cpp', 'C-style assert macro on line 3'),
             ('d.hpp', 'Unnamed namespace12')])

    def test_summary_matches_reported_cases(self):
        for log, failures in [('', 0), ('a.cpp: *a* first, *b* second\n', 2)]:
            with self.subTest(log=log):
                suite = convert(StringIO(log)).documentElement
                cases = suite.getElementsByTagName('testcase')
                self.assertEqual(len(cases), max(1, failures))
                self.assertEqual(len(suite.getElementsByTagName('failure')), failures)
                self.assertEqual(suite.getAttribute('tests'), str(len(cases)))
                self.assertEqual(suite.getAttribute('failures'), str(failures))
                self.assertEqual(suite.getAttribute('errors'), '0')


if __name__ == '__main__':
    unittest.main()
