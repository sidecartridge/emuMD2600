#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""md2600-template's own checks of its app on emuMD2600, at a commit, with this
repository in the place of its emu/emumd2600. Then the same app with
examples/booster's stand-in: its own power-on check, hand-over and way back.

Its checkout ($MD2600_TEMPLATE, or beside this repository) is only read. Without
it, or the commit in it, there is nothing to check, and it says so.
"""
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile

COMMIT = "1a0e079"
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__))))
TEMPLATE = os.environ.get("MD2600_TEMPLATE") or os.path.join(ROOT, "..", "md2600-template")
SRC = os.path.join(ROOT, "build", "md2600-template", COMMIT)
APP = os.path.join(SRC, "build", "emu", "app.mdfw")
BOOSTER = os.path.join(ROOT, "examples", "booster", "build", "booster.mdfw")
sys.path.insert(0, os.path.join(ROOT, "tests"))
from run_test import MDFW, check_all  # noqa: E402

# What the checks and mdfw.ini use.
PATHS = ("mdfw.ini", "version.txt", "emu", "rp/src", "tests/emu")


def has(repo, commit):
    return os.path.isdir(repo) and subprocess.run(
        ["git", "-C", repo, "cat-file", "-e", commit + "^{commit}"],
        stderr=subprocess.DEVNULL).returncode == 0


def fetch():
    """Its files at the commit, in SRC. False if there is no such commit."""
    if not has(TEMPLATE, COMMIT):
        print("template_test: SKIPPED, no commit %s in %s" % (COMMIT, TEMPLATE))
        return False
    shutil.rmtree(SRC, ignore_errors=True)
    tree = subprocess.run(["git", "-C", TEMPLATE, "archive", COMMIT, *PATHS],
                          check=True, stdout=subprocess.PIPE).stdout
    with tarfile.open(fileobj=io.BytesIO(tree)) as tar:
        tar.extractall(SRC, **({"filter": "data"} if hasattr(tarfile, "data_filter") else {}))
    emu = os.path.join(SRC, "emu", "emumd2600")  # the submodule: empty here
    if os.path.isdir(emu):
        os.rmdir(emu)
    os.symlink(ROOT, emu)
    return True


def check_booster(tv, lines):
    """There and back twice: the app asks, and the stand-in launches it. Every
    hand-over triggered, and nothing was read while the board was silent."""
    def check(tmp):
        report, script = os.path.join(tmp, tv + ".json"), os.path.join(tmp, "back.txt")
        with open(script, "w") as f:
            f.write("60 set vcsromBackToBooster 1\n200 set vcsromBackToBooster 1\n")
        r = subprocess.run([MDFW, "run", "--headless", "--timeout", "60", "--tv", tv, "--frames", "300",
                            "--report", report, "--script", script, "--booster", BOOSTER,
                            "-O", "launch=500", APP],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        assert r.returncode == 0, r.stdout
        with open(report) as f:
            j = json.load(f)
        v = j["variables"]
        assert (v["mdfw.in_booster"], v["mdfw.changes"], v["mdfw.dark_reads"]) == (0, 4, 0), v
        assert (v["vcsromLive"], v["vcsromPoweronReason"], v["vcsromStartupError"],
                v["vcsromTvStandard"]) == (1, 0, 0, int(tv == "ntsc")), v
        assert set(j["lines"][-30:]) == {lines}, j["lines"]
    return check


def main():
    if not fetch():
        return 0
    failed = subprocess.run([sys.executable, os.path.join(SRC, "tests", "emu", "app_test.py")]).returncode
    subprocess.run([MDFW, "build", "-f", os.path.join(ROOT, "examples", "booster", "mdfw.ini")],
                   check=True, stdout=subprocess.DEVNULL)
    return failed or check_all("template_test", [
        ("with the stand-in for Booster, PAL", check_booster("pal", 312)),
        ("with the stand-in for Booster, NTSC", check_booster("ntsc", 262))])


if __name__ == "__main__":
    sys.exit(main())
