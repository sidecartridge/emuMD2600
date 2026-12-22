#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""md2600-template's own checks of its app on emuMD2600, at a commit, with this
repository in the place of its emu/emumd2600.

Its checkout ($MD2600_TEMPLATE, or beside this repository) is only read. Without
it, or the commit in it, there is nothing to check, and it says so.
"""
import io
import os
import shutil
import subprocess
import sys
import tarfile

COMMIT = "ce859fd"
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__))))
TEMPLATE = os.environ.get("MD2600_TEMPLATE") or os.path.join(ROOT, "..", "md2600-template")
SRC = os.path.join(ROOT, "build", "md2600-template", COMMIT)
# What the checks and mdfw.ini use.
PATHS = ("mdfw.ini", "version.txt", "emu", "rp/src", "tests/emu")


def has(repo, commit):
    return os.path.isdir(repo) and subprocess.run(
        ["git", "-C", repo, "cat-file", "-e", commit + "^{commit}"],
        stderr=subprocess.DEVNULL).returncode == 0


def main():
    if not has(TEMPLATE, COMMIT):
        print("template_test: SKIPPED, no commit %s in %s" % (COMMIT, TEMPLATE))
        return 0
    shutil.rmtree(SRC, ignore_errors=True)
    tree = subprocess.run(["git", "-C", TEMPLATE, "archive", COMMIT, *PATHS],
                          check=True, stdout=subprocess.PIPE).stdout
    with tarfile.open(fileobj=io.BytesIO(tree)) as tar:
        tar.extractall(SRC, **({"filter": "data"} if hasattr(tarfile, "data_filter") else {}))
    emu = os.path.join(SRC, "emu", "emumd2600")  # the submodule: empty here
    if os.path.isdir(emu):
        os.rmdir(emu)
    os.symlink(ROOT, emu)
    return subprocess.run([sys.executable, os.path.join(SRC, "tests", "emu", "app_test.py")]).returncode


if __name__ == "__main__":
    sys.exit(main())
