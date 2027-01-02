#!/usr/bin/env python3
#
# Copyright (c) 2026 Pratyush Kumar
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""Tests for hpx_stat_viewer.py, on output as HPX prints it."""

import os
import subprocess
import sys
import tempfile
import threading
import unittest

VIEWER = os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "..", "hpx_stat_viewer.py")

TOTAL = "/threads{locality#0/total/total}/count/cumulative"
UPTIME = "/runtime{locality#0/total}/uptime"


def run_viewer(text, *args):
    """Replays text, returns the last dashboard drawn and stderr."""
    with tempfile.TemporaryDirectory() as directory:
        log = os.path.join(directory, "counters.csv")
        with open(log, "w", encoding="utf-8") as f:
            f.write(text)
        result = subprocess.run(
            [sys.executable, VIEWER, "--replay", log, "--speed", "0", *args],
            env={**os.environ, "PYTHONIOENCODING": "utf-8"},
            capture_output=True, encoding="utf-8", check=True, timeout=30)
    return result.stdout.split("\033[2J\033[H")[-1], result.stderr


class TestStatViewer(unittest.TestCase):
    def assert_shows(self, screen, name, value):
        for line in screen.splitlines():
            if line.startswith(name[-42:]) or line.startswith("..." + name[-42:]):
                self.assertIn(f"{value:.3f}", line)
                return
        self.fail(f"{name} is not shown in:\n{screen}")

    def test_text(self):
        screen, _ = run_viewer(
            f"{TOTAL},1,0.009581,[s],39\n"
            f"{UPTIME},1,0.009612,[s],0.009612,[s]\n"
            "sum check 1.5\n"
            f"{TOTAL},2,0.209581,[s],52\n"
            f"{UPTIME},2,0.209612,[s],0.209612,[s]\n")
        self.assert_shows(screen, TOTAL, 52)
        self.assert_shows(screen, UPTIME, 0.209612)

    def test_csv(self):
        screen, _ = run_viewer(
            f"{TOTAL},{UPTIME}\n42,0.0118077\nsum check 1.5\n70,0.213116\n")
        self.assert_shows(screen, TOTAL, 70)
        self.assert_shows(screen, UPTIME, 0.213116)

    def test_csv_short(self):
        screen, _ = run_viewer("sum check 1.5\ntasks,up\n14,0.5\n36,0.856626\n")
        self.assert_shows(screen, "tasks", 36)
        self.assert_shows(screen, "up", 0.856626)
        self.assertIn("[DONE]", screen)

    def test_csv_after_other_numbers(self):
        screen, _ = run_viewer("starting\n17\ntasks,up\n14,0.5\n")
        self.assert_shows(screen, "tasks", 14)
        self.assert_shows(screen, "up", 0.5)

    def test_csv_single_counter_after_other_numbers(self):
        screen, _ = run_viewer(f"starting\n17\n{UPTIME}\n0.5\n")
        self.assert_shows(screen, UPTIME, 0.5)
        self.assertNotIn("starting", screen)

    def test_discarded_guess_does_not_count(self):
        for output in (f"{UPTIME}\ninvalid\n", f"{UPTIME},1,0.1,[s],invalid\n",
                       "tasks,up\ninvalid,invalid\n"):
            with self.subTest(output=output):
                screen, _ = run_viewer("starting\n17\n" + output)
                self.assertIn("No counter values found", screen)
                self.assertNotIn("[DONE]", screen)

    def test_other_numbers_keep_csv_header(self):
        screen, _ = run_viewer(
            "tasks,up\n14,0.5\nElapsed time\n1.23\n36,0.85\n")
        self.assert_shows(screen, "tasks", 36)
        self.assert_shows(screen, "up", 0.85)
        self.assertNotIn("Elapsed", screen)

    def test_full_names_replace_csv_header(self):
        screen, _ = run_viewer(
            f"a,b\n1,2\n{TOTAL},{UPTIME}\n42,0.25\n")
        self.assert_shows(screen, TOTAL, 42)
        self.assert_shows(screen, UPTIME, 0.25)
        self.assertNotIn("\nb  ", screen)

    def test_appended_csv_run_starts_over(self):
        for first in (TOTAL, UPTIME):
            with self.subTest(first=first):
                screen, _ = run_viewer(f"{first}\n42\n{UPTIME}\n0.25\n")
                self.assert_shows(screen, UPTIME, 0.25)
                self.assertNotIn(TOTAL[-42:], screen)
                self.assertIn("(Seq: 1)", screen)
                self.assertNotIn("DROP", screen)

    def test_appended_run_without_visible_values(self):
        for value, args in (("invalid", ()), ("1", ("--filter", "threads"))):
            with self.subTest(value=value):
                screen, _ = run_viewer(
                    f"{TOTAL}\n42\n{UPTIME}\n{value}\n", *args)
                self.assertNotIn(TOTAL[-42:], screen)
                self.assertIn("[DONE]", screen)
                self.assertNotIn("No counter values found", screen)

    def test_other_numbers_in_text(self):
        for text in (f"{TOTAL},1,0.1,[s],39\nElapsed time\n1.23\n",
                     f"Elapsed time\n1.23\n{TOTAL},1,0.1,[s],39\n"):
            screen, _ = run_viewer(text)
            self.assert_shows(screen, TOTAL, 39)
            self.assertNotIn("Elapsed", screen)

    def test_live_csv_is_drawn_right_away(self):
        with subprocess.Popen(
                [sys.executable, "-u", VIEWER], stdin=subprocess.PIPE,
                stdout=subprocess.PIPE, encoding="utf-8",
                env={**os.environ, "PYTHONIOENCODING": "utf-8"}) as viewer:
            timer = threading.Timer(20, viewer.kill)
            timer.start()
            viewer.stdin.write("tasks,up\n14,0.5\n")
            viewer.stdin.flush()  # the pipe stays open
            shown = any(line.startswith("up ") for line in viewer.stdout)
            timer.cancel()
            viewer.kill()
        self.assertTrue(shown)

    def test_very_long_line(self):
        screen, _ = run_viewer("x" * 140000 + "\ntasks,up\n14,0.5\n")
        self.assert_shows(screen, "tasks", 14)

    def test_negative_values(self):
        screen, _ = run_viewer("small,large\n-1,-1000\n")
        self.assert_shows(screen, "large", -1000)
        self.assertLess(max(map(len, screen.splitlines())), 200)

    def test_quoted_name(self):
        name = "/arithmetics/add@/a{locality#0/total}/x,/b{locality#0/total}/x"
        screen, _ = run_viewer(f'"{name}",1,0.1,[s],7\n')
        self.assert_shows(screen, name, 7)

    def test_values_that_are_no_number(self):
        screen, _ = run_viewer("bad,tasks\ninvalid,5\n")
        self.assert_shows(screen, "tasks", 5)
        self.assertNotIn("bad", screen)

    def test_header_does_not_match(self):
        screen, stderr = run_viewer("tasks,up\n23,5,5,6,0.008\n32,5,5,8,0.2\n")
        self.assertNotIn("tasks", screen)
        self.assertEqual(stderr.count("2 names"), 1)
        self.assertIn("5 values", stderr)

    def test_no_counters(self):
        screen, _ = run_viewer("sum check 1.5\n")
        self.assertIn("No counter values found", screen)
        screen, _ = run_viewer(
            f"{TOTAL}\n42\n{UPTIME}\n1\n", "--filter", "missing")
        self.assertIn("No counter values found", screen)

    def test_filter(self):
        screen, _ = run_viewer("tasks,up\n14,0.5\n", "--filter", "tasks")
        self.assert_shows(screen, "tasks", 14)
        self.assertNotIn("up  ", screen)


if __name__ == "__main__":
    unittest.main()
