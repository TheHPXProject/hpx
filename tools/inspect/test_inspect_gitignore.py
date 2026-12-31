# Copyright (c) 2026 The STE||AR Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

_INSPECT_BIN = None


def _default_inspect_bin():
    if _INSPECT_BIN:
        return Path(_INSPECT_BIN)
    env_bin = os.environ.get("HPX_INSPECT")
    if env_bin:
        return Path(env_bin)
    repo_root = Path(__file__).resolve().parents[2]
    return repo_root / "build" / "bin" / "inspect"


def _git(cwd, *args):
    subprocess.run(["git", *args], cwd=cwd, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)


class TestInspectGitignore(unittest.TestCase):
    def setUp(self):
        self.inspect_bin = _default_inspect_bin().resolve()
        if not self.inspect_bin.is_file():
            self.fail(f"inspect binary not found: {self.inspect_bin}")

        self.tmp = tempfile.TemporaryDirectory()
        self.base = Path(self.tmp.name)
        self.repo = self.base / "repo"
        self.external = self.base / "external_dir"
        self.repo.mkdir()
        self.external.mkdir()

        # Intentional tab / missing-license violations in every test file except ok.hpp
        bad_content = "\tint x = 1;\n"
        (self.external / "bad_ext.hpp").write_text(bad_content, encoding="utf-8")

        _git(self.repo, "init", "-q")
        _git(self.repo, "config", "user.email", "test@example.com")
        _git(self.repo, "config", "user.name", "Test")

        (self.repo / ".gitignore").write_text(
            "ignored_dir/\nignored_file.hpp\nignored_link\ntracked_ignored.hpp\n",
            encoding="utf-8",
        )
        (self.repo / "ignored_dir").mkdir()
        (self.repo / "ignored_dir" / "bad_dir.hpp").write_text(
            bad_content, encoding="utf-8"
        )
        (self.repo / "ignored_file.hpp").write_text(bad_content, encoding="utf-8")
        os.symlink(self.external, self.repo / "ignored_link")

        # Tracked file that matches a .gitignore rule must still be inspected
        (self.repo / "tracked_ignored.hpp").write_text(bad_content, encoding="utf-8")
        (self.repo / "ok.hpp").write_text(
            "//  Copyright (c) 2026 Test\n"
            "//\n"
            "//  SPDX-License-Identifier: BSL-1.0\n"
            "//  Distributed under the Boost Software License, Version 1.0. (See accompanying\n"
            "//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)\n\n"
            "#pragma once\n",
            encoding="utf-8",
        )

        _git(self.repo, "add", ".gitignore", "ok.hpp")
        _git(self.repo, "add", "-f", "tracked_ignored.hpp")
        _git(self.repo, "commit", "-q", "-m", "initial")

    def tearDown(self):
        self.tmp.cleanup()

    def _run_inspect(self, target):
        return subprocess.run(
            [str(self.inspect_bin), "--text", "--all", str(target)],
            capture_output=True,
            text=True,
        )

    def test_skips_ignored_entries_but_checks_tracked_files(self):
        result = self._run_inspect(self.repo)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("tracked_ignored.hpp", result.stdout)
        self.assertNotIn("ignored_file.hpp", result.stdout)
        self.assertNotIn("bad_dir.hpp", result.stdout)
        self.assertNotIn("bad_ext.hpp", result.stdout)
        self.assertNotIn("ok.hpp", result.stdout)

    def test_explicit_ignored_root_is_still_inspected(self):
        result = self._run_inspect(self.repo / "ignored_dir")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("bad_dir.hpp", result.stdout)


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "--inspect":
        _INSPECT_BIN = sys.argv[2]
        del sys.argv[1:3]
    unittest.main()
