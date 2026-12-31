# Copyright (c) 2026 Ishan Kale
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import unittest
from unittest.mock import patch

import perftests_timeline as timeline


class TestTimeline(unittest.TestCase):
    def test_nonfinite_medians(self):
        row = dict(commit_date='2026-01-01', first_parent_count='1',
            benchmark='bench', name='case', executor='exec', node='node')
        rows = [dict(row, commit=str(i), median=value) for i, value in
            enumerate(['1', 'inf', '-inf', 'nan', '2'])]
        with patch.object(timeline, 'read_timeline_rows', return_value=rows):
            benchmarks, commits = timeline.read_timeline('timeline.csv')
        self.assertEqual(set(commits), {'0', '4'})
        self.assertEqual(benchmarks['bench']['case', 'exec', 'node'],
            [('0', 1.0, ''), ('4', 2.0, '')])


if __name__ == '__main__':
    unittest.main()
