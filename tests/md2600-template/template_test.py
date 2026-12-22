#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""md2600-template's app, at a commit, as a .mdfw in Stella: its own main()
starts, serves, and refuses to start as it does on the board.

Its checkout ($MD2600_TEMPLATE, or beside this repository) is only read. Without
it, or the commit in it, there is nothing to check, and it says so.
"""
import io
import json
import os
import re
import subprocess
import sys
import tarfile

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from run_test import MDFW, check_all, png  # noqa: E402

COMMIT = "23270d9"
ROOT = os.path.dirname(os.path.dirname(HERE))
TEMPLATE = os.environ.get("MD2600_TEMPLATE") or os.path.join(ROOT, "..", "md2600-template")
OUT = os.path.join(ROOT, "build", "md2600-template")
SRC = os.path.join(OUT, COMMIT)
APP = os.path.join(OUT, "app.mdfw")
UUID = "44444444-4444-4444-8444-444444444444"

INI = """[firmware]
name = template
version = {commit}
uuid = {uuid}
output = {app}
build_dir = {out}/mdfw

[sources]
files =
    {here}/glue.c
    {src}/rp/src/poweron.c
    {src}/rp/src/startup.c
    {src}/rp/src/handover.c
    {src}/rp/src/keptword.c
    {src}/rp/src/tvsetting.c

[compile]
include =
    {src}/rp/src
    {src}/rp/src/include
board = {src}/rp/src/boots.h
defines =
    CURRENT_APP_UUID_KEY="{uuid}"
    VCSROM_HANDOVER=1
    RELEASE_VERSION="{commit}"
    RELEASE_DATE="test"
    _DEBUG=1

[variables]
report =
    {here}/glue.c: vcsromLive
    {here}/glue.c: vcsromPoweronReason
    {here}/glue.c: vcsromStartupError
    {here}/glue.c: vcsromChoice
    {here}/glue.c: vcsromTvStandard
    {here}/glue.c: vcsromFirstAddr[0]
    {here}/glue.c: vcsromFirstAddr[1]
    {here}/glue.c: vcsromFrameMarks
    {here}/glue.c: vcsromFailMarks
    {here}/glue.c: vcsromFrameRate
    {here}/glue.c: vcsromHandover.asked
""".replace("boots.h", "boards/include/boards/sidecartridge_vcs_16mb_rp2350b.h")


def git(repo, *args):
    return subprocess.run(["git", "-C", repo, *args], check=True, stdout=subprocess.PIPE).stdout


def has(repo, commit):
    return os.path.isdir(repo) and subprocess.run(
        ["git", "-C", repo, "cat-file", "-e", commit + "^{commit}"],
        stderr=subprocess.DEVNULL).returncode == 0


def write(path, data):
    if not os.path.exists(path) or open(path, "rb").read() != data:
        with open(path, "wb") as f:
            f.write(data)


def prepare():
    if not os.path.isdir(SRC):
        with tarfile.open(fileobj=io.BytesIO(git(TEMPLATE, "archive", COMMIT, "rp/src"))) as tar:
            tar.extractall(SRC, **({"filter": "data"} if hasattr(tarfile, "data_filter") else {}))
    write(os.path.join(SRC, "rp", "src", "build_id.h"),
          b'#define RELEASE_BUILD_ID "%s"\n' % COMMIT.encode())
    ini = os.path.join(OUT, "mdfw.ini")
    write(ini, INI.format(commit=COMMIT, uuid=UUID, app=APP, out=OUT, src=SRC, here=HERE).encode())
    subprocess.run([MDFW, "build", "-f", ini], check=True, stdout=subprocess.DEVNULL)
    # The app's ROMs by themselves, to compare the pictures.
    for tv, header, array in (("pal", "hand_firmware.h", "hand_rom"),
                              ("ntsc", "hand_ntsc_firmware.h", "hand_ntsc_rom")):
        with open(os.path.join(SRC, "rp", "src", "include", header)) as f:
            text = re.sub(r"//.*|/\*.*?\*/", "", f.read())
        body = re.search(array + r"\[[^=]*=\s*\{([^}]*)\}", text).group(1)
        rom = bytes(int(b, 0) for b in body.replace(",", " ").split())
        assert len(rom) == 4096, len(rom)
        write(os.path.join(OUT, tv + ".bin"), rom)


def run(tmp, name, what, *options, tv="pal", frames=300, status=0):
    report, shot = os.path.join(tmp, name + ".json"), os.path.join(tmp, name + ".png")
    cmd = [MDFW, "run", "--headless", "--timeout", "100", "--tv", tv, "--frames", str(frames),
           "--report", report, "--screenshot", shot]
    for o in options:
        cmd += ["-O", o]
    r = subprocess.run(cmd + [what], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                       errors="replace")
    assert r.returncode == status, "status %d, not %d:\n%s" % (r.returncode, status, r.stdout)
    with open(report) as f:
        return json.load(f), shot, r.stdout


def check_start(tv, standard, lines, rate):
    def check(tmp):
        j, shot, said = run(tmp, tv, APP, tv=tv)
        v = j["variables"]
        assert (v["vcsromLive"], v["vcsromPoweronReason"], v["vcsromStartupError"]) == (1, 0, 0), v
        assert (v["vcsromFirstAddr[0]"], v["vcsromFirstAddr[1]"]) == (0xFFC, 0xFFD), v
        assert (v["vcsromTvStandard"], v["vcsromChoice"], v["mdfw.emul_led"]) == (standard, 0, 1), v
        # The marks of the first frame come before the app counts them.
        assert 295 <= v["vcsromFrameMarks"] <= 300 and v["vcsromFrameRate"] in rate, v
        assert v["vcsromFailMarks"] == 0 and set(j["lines"][2:]) == {lines}, (v, j["lines"])
        assert "SidecarTridge Multi-device 2600 template. " + COMMIT in said, said
        _, alone, _ = run(tmp, tv + "-alone", os.path.join(OUT, tv + ".bin"), tv=tv)
        assert png(shot) == png(alone), "not the ROM's own picture"
    return check


def check_handover(tmp):
    """The app waits for the 6507 to leave by reading the pins' registers."""
    j, _, said = run(tmp, "handover", APP, "ask=2000")
    assert "that loop is modelled, not run" in said, said
    assert j["variables"]["vcsromHandover.asked"] == 1, j["variables"]


def check_refused(name, reason, *options):
    """No Booster in flash: the app blinks its error 1 and serves nothing, so
    the 6507 finds no program."""
    def check(tmp):
        j, _, _ = run(tmp, name, APP, *options, status=6)
        v = j["variables"]
        assert (v["vcsromLive"], v["vcsromPoweronReason"], v["vcsromStartupError"]) \
            == (0, reason, 1), v
        # On for 200 ms, off for 1.7 s, on: the 2 s before the 6507 starts.
        assert v["mdfw.emul_led_changes"] == 3, v
    return check


def check_jump(tmp):
    flash = os.path.join(tmp, "booster.bin")
    with open(flash, "wb") as f:
        f.seek(0x800000)
        f.write((0x20082000).to_bytes(4, "little") + (0x108001F5).to_bytes(4, "little"))
    j, _, _ = run(tmp, "jump", APP, "select=0+1000", "flash=" + flash, status=10)
    assert "0x108001f5" in j["board"]["why"], j["board"]


CHECKS = [
    ("the app starts and serves its PAL ROM", check_start("pal", 0, 312, (50, 51))),
    ("and its NTSC one", check_start("ntsc", 1, 262, (59, 60, 61))),
    ("its hand-over is asked for, and is not modelled yet", check_handover),
    ("SELECT held, no Booster: error 1", check_refused("select", 1, "select=0+100000")),
    ("no settings, no Booster: error 1", check_refused("blank", 3, "settings=0")),
    ("SELECT held, a Booster: the run ends there", check_jump),
]


def main():
    if not has(TEMPLATE, COMMIT):
        print("template_test: SKIPPED, no commit %s in %s" % (COMMIT, TEMPLATE))
        return 0
    prepare()
    return check_all("template_test", CHECKS)


if __name__ == "__main__":
    sys.exit(main())
