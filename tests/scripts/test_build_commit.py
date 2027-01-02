#!/usr/bin/env python3
# Copyright (c) 2027 The kirimaspice Authors
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""The commit that --version names is that of the source tree, found at every build.

  test_build_commit.py <cmake> <tools/write_build_commit.cmake>
"""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

CMAKE, SCRIPT = sys.argv[1:3]
GIT = shutil.which("git")
# No settings of the user, and no repository of a hook that runs the tests
ENVIRONMENT = {name: value for name, value in os.environ.items() if not name.startswith("GIT_")} | {
    "GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1"}


@unittest.skipUnless(GIT, "needs git")
class BuildCommit(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name).resolve()
        self.source = self.folder / "source"
        self.source.mkdir()
        self.output = self.folder / "build_commit.cpp"

    def git(self, *arguments, folder=None):
        return subprocess.run([GIT, "-c", "user.name=t", "-c", "user.email=t@users.noreply.github.com", *arguments],
                              cwd=folder or self.source, env=ENVIRONMENT, check=True, capture_output=True, text=True).stdout.strip()

    def commit(self, text, folder=None):
        folder = folder or self.source
        if not (folder / ".git").exists():
            self.git("init", "-q", folder=folder)
        (folder / "file").write_text(text)
        self.git("add", "file", folder=folder)
        self.git("commit", "-q", "-m", text, folder=folder)
        return self.git("rev-parse", "HEAD", folder=folder)

    def written(self, git=GIT, **environment):
        subprocess.run([CMAKE, f"-DGIT={git}", f"-DSOURCE={self.source}", f"-DOUTPUT={self.output}", "-P", SCRIPT],
                       env=ENVIRONMENT | environment, check=True)
        return re.search(r'^const char kBuildCommit\[\] = "(.*)";$', self.output.read_text(), re.MULTILINE)[1]

    def test_follows_the_source_tree(self):
        first = self.commit("one")
        self.assertEqual(self.written(), first[:8])
        before = self.output.stat().st_mtime_ns
        self.assertEqual(self.written(), first[:8])
        self.assertEqual(self.output.stat().st_mtime_ns, before)  # nothing to compile again
        (self.source / "file").write_text("changed")
        self.assertEqual(self.written(), first[:8] + "-dirty")
        second = self.commit("two")
        self.git("tag", "v1")
        self.assertEqual(self.written(), second[:8])

    def test_empty_without_a_repository(self):
        self.assertEqual(self.written(), "")
        # An archive that was unpacked within the repository of something else
        self.commit("outer", self.folder)
        self.assertEqual(self.written(), "")

    def test_empty_without_git(self):
        self.commit("one")
        self.assertEqual(self.written(git=""), "")

    def test_ignores_the_repository_of_a_hook(self):
        other = self.folder / "other"
        other.mkdir()
        self.commit("other", other)
        own = self.commit("own")
        self.assertEqual(self.written(GIT_DIR=str(other / ".git"), GIT_WORK_TREE=str(other)), own[:8])


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
