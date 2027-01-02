# Copyright (c) 2027 Ishan Kale
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import tempfile
import unittest
from pathlib import Path

import perftests_history as history


class TestHistory(unittest.TestCase):
    def test_append_to_empty_month(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, '2026-01.csv').touch()
            history.split([dict(commit_date='2026-01-01', commit='a')], directory)
            rows = list(history.read_timeline_rows(directory))
            self.assertEqual([r['commit'] for r in rows], ['a'])

    def test_append_without_final_newline(self):
        with tempfile.TemporaryDirectory() as directory:
            first = dict(commit_date='2026-01-01', commit='a', directory='run-a')
            history.split([first], directory)
            path = Path(directory, '2026-01.csv')
            path.write_bytes(path.read_bytes().rstrip(b'\n'))
            history.split([dict(commit_date='2026-01-02', commit='b')], directory)
            rows = list(history.read_timeline_rows(directory))
            self.assertEqual([r['commit'] for r in rows], ['a', 'b'])
            self.assertEqual(rows[0]['directory'], 'run-a')


if __name__ == '__main__':
    unittest.main()
