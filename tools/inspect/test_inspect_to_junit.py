# Copyright (c) 2026 Ishan Kale
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import unittest
from io import StringIO

from inspect_to_junit import convert


class TestInspectReport(unittest.TestCase):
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
