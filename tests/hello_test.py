#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""The example, in Stella with no window: its pictures, its buttons, its
restart, and the build of it that must fail. Needs mdfw stella first.

  hello_test.py            the checks
  hello_test.py --store    store the pictures, to look at before committing
"""
import importlib.machinery
import importlib.util
import json
import os
import subprocess
import sys
import tempfile

from run_test import HERE, MDFW, check_all, png

HELLO = os.path.join(HERE, "..", "examples", "hello")
PRESSES = ("select=100+50,200+50", "up=400")


def run(tmp, name, tv, *options, app="hello", frames=300, status=0):
    report, shot = os.path.join(tmp, name + ".json"), os.path.join(tmp, name + ".png")
    cmd = [MDFW, "run", "--headless", "--timeout", "60", "--tv", tv, "--frames", str(frames),
           "--report", report, "--screenshot", shot]
    for o in options:
        cmd += ["-O", o]
    r = subprocess.run(cmd + [os.path.join(HELLO, "build", app + ".mdfw")],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    assert r.returncode == status, "status %d, not %d:\n%s" % (r.returncode, status, r.stdout)
    with open(report) as f:
        return json.load(f), shot, r.stdout


def rom_frames(j):
    assert j["ram"][0] == 0xA5, j["ram"][:4]
    return j["ram"][2] | j["ram"][3] << 8


def check_plain(tv, lines):
    def check(tmp):
        j, shot, said = run(tmp, tv, tv)
        v = j["variables"]
        assert v["s_ntsc_console"] == (tv == "ntsc"), v
        assert (v["s_colour"], v["s_presses"], v["s_restarted"]) == (0, 0, 0), v
        assert v["s_frames"] == rom_frames(j) and v["s_frames"] >= 298, (v, rom_frames(j))
        assert set(j["lines"][2:]) == {lines}, j["lines"]
        assert (v["mdfw.emul_led"], v["mdfw.emul_led_changes"]) == (1, 1), v
        assert "serving the %s program, colour 0" % tv.upper() in said, said
        assert png(shot) == png(os.path.join(HELLO, "hello-%s.png" % tv)), "not the stored picture"
    return check


def check_select(tmp):
    j, shot, _ = run(tmp, "select", "pal", "select=1000,2000")
    v = j["variables"]
    assert (v["s_presses"], v["s_colour"], v["s_restarted"]) == (2, 2, 0), v
    assert png(shot) != png(os.path.join(HELLO, "hello-pal.png")), "the colour did not change"


def check_restart(tmp):
    """The colour comes back, the rest starts again, and the console never
    stopped. Twice the same."""
    j, shot, said = run(tmp, "restart", "pal", *PRESSES, frames=60)
    v = j["variables"]
    assert (v["s_restarted"], v["s_colour"], v["s_presses"]) == (1, 2, 0), v
    assert v["s_frames"] == rom_frames(j) and 30 <= v["s_frames"] <= 40, (v, rom_frames(j))
    assert (v["mdfw.emul_led"], v["mdfw.emul_led_changes"]) == (1, 3), v
    assert said.count("asked for a reboot") == 1, said
    again, shot2, _ = run(tmp, "again", "pal", *PRESSES, frames=60)
    assert j == again and open(shot, "rb").read() == open(shot2, "rb").read(), "not the same twice"


def check_every_cycle(tmp):
    """The same for the 6507 with the cores woken at each cycle. That is slow,
    more so in a container, so the restart comes within a few frames."""
    presses = ("select=5+30", "up=40+40")
    j, shot, _ = run(tmp, "soon", "pal", *presses, frames=8)
    every, shot2, _ = run(tmp, "every", "pal", "every_cycle=1", *presses, frames=8)
    assert j["variables"]["s_restarted"] == 1 and j["variables"]["s_colour"] == 1, j["variables"]
    assert every["variables"]["mdfw.served"] == j["variables"]["mdfw.served"], "another run"
    assert png(shot2) == png(shot)


def check_fails(tmp):
    """Back too soon, the 6507 finds no ROM and runs wild: here into a write
    that the board, back later, drives against."""
    j, _, _ = run(tmp, "fails", "pal", *PRESSES, app="hello-fails", status=11)
    assert j["variables"]["s_restarted"] == 1, j["variables"]


def load_mdfw():
    loader = importlib.machinery.SourceFileLoader("mdfw", MDFW)
    mdfw = importlib.util.module_from_spec(importlib.util.spec_from_loader("mdfw", loader))
    loader.exec_module(mdfw)
    return mdfw


def check_handover_header(tmp):
    """The runtime's wait is for a firmware whose handover.h has that function
    and its address; another file of that name is left alone."""
    mdfw = load_mdfw()
    wait, addr = "bool handover_waitTrigger(uint32_t waitUs);\n", "#define HANDOVER_TRIGGER_ADDR "
    for text, found in ((addr + "0xFF0U\n" + wait, "0xFF0"), (addr + "(4080)  // A0-A11\n" + wait, "4080"),
                        (addr + "0xFF0U\n", None), (wait, None), ("class Handover {};\n", None),
                        (addr + "0xFF0U\n" + wait.replace("uint32_t waitUs", "void"), None),
                        (addr + "0xFF0U\nstatic inline " + wait.replace(";", " { return true; }"), None),
                        (addr + "(PAGE + 0xF0)\n" + wait, None)):
        with open(os.path.join(tmp, "handover.h"), "w") as f:
            f.write(text)
        for name, line in (("h.c", ""), ("h.ini", "[sources]\nfiles = h.c\n[compile]\ninclude = .\n")):
            with open(os.path.join(tmp, name), "w") as f:
                f.write(line)
        flags = [f for f in mdfw.compile_flags(mdfw.Project(os.path.join(tmp, "h.ini")))
                 if "HANDOVER" in f]
        assert flags == (["-DMDFW_HANDOVER_TRIGGER=" + found] if found else []), (text, flags)


def check_board_pins(tmp):
    """A board's header says which pins its radio has: mdfw adds none."""
    mdfw = load_mdfw()
    for name, text in (("board.h", ""), ("a.c", ""), ("mdfw.ini", (
            "[sources]\nfiles = a.c\n[compile]\nboard = board.h\n[wifi]\n"))):
        with open(os.path.join(tmp, name), "w") as f:
            f.write(text)
    proj = mdfw.Project(os.path.join(tmp, "mdfw.ini"))
    proj.lwip_dir = tmp
    flags = " ".join(mdfw.compile_flags(proj))
    assert "CYW43_LWIP=1" in flags and "CYW43_WL_GPIO" not in flags, flags
    assert "PICO_FLASH_SIZE" not in flags and "BOARD_TYPE" not in flags, flags


CHECKS = [
    ("PAL", check_plain("pal", 312)),
    ("NTSC", check_plain("ntsc", 262)),
    ("SELECT changes the colour", check_select),
    ("UP restarts the board", check_restart),
    ("the same at every cycle", check_every_cycle),
    ("the build that must fail", check_fails),
    ("a board's own pins", check_board_pins),
    ("which handover.h has the wait", check_handover_header),
]


def main():
    for ini in ("mdfw.ini", "mdfw-fails.ini"):
        subprocess.run([MDFW, "build", "-f", os.path.join(HELLO, ini)], check=True,
                       stdout=subprocess.DEVNULL)
    if sys.argv[1:] != ["--store"]:
        return check_all("hello_test", CHECKS)
    with tempfile.TemporaryDirectory(prefix="mdfw-test-") as tmp:
        for tv in ("pal", "ntsc"):
            os.replace(run(tmp, tv, tv)[1], os.path.join(HELLO, "hello-%s.png" % tv))
    return 0


if __name__ == "__main__":
    sys.exit(main())
