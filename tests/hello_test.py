#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""The example, in Stella with no window: its pictures, its buttons, its
restart, and the build of it that must fail. Needs mdfw stella first.

  hello_test.py            the checks
  hello_test.py --store    store the pictures, to look at before committing
"""
import contextlib
import importlib.machinery
import importlib.util
import io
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


def check_replace(tmp):
    """The build with one source replaced, which includes the original from its
    own place and sees the headers beside it. The usual build stays as it was."""
    main = os.path.join(HELLO, "firmware", "main.c")
    usual = os.path.join(HELLO, "build", "hello.mdfw")
    with open(usual, "rb") as f:
        before = f.read()
    def build(source, out, status=0, name="firmware/main.c"):
        r = subprocess.run([MDFW, "build", "-f", os.path.join(HELLO, "mdfw.ini"),
                            "--replace", name + "=" + source, "-o", out],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        assert r.returncode == status, r.stdout
        return r.stdout
    def presses(path):
        r = subprocess.run([MDFW, "run", "--headless", "--frames", "20", "--tv", "pal", "--report",
                            out + ".json", path], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        assert r.returncode == 0, r.stdout
        with open(out + ".json") as f:
            return json.load(f)["variables"]["s_presses"]
    out = os.path.join(tmp, "one.mdfw")
    for frames, name in ((7, "seven.c"), (9, "nine.c"), (7, "seven.c")):
        path = os.path.join(HELLO, "build", name)  # each path has a build folder
        with open(path, "w") as f:
            f.write('#include "romemul.h"\n#include "%s"\nstatic __attribute__((constructor)) void broken(void) '
                    '{ s_presses = %d; }\n' % (os.path.relpath(main, os.path.dirname(path)), frames))
        build(path, out)
        assert presses(out) == frames, name
    # Another file takes the name, and is older than what was built from it.
    os.replace(os.path.join(HELLO, "build", "nine.c"), path)
    os.utime(path, (1, 1))
    build(path, out)
    assert presses(out) == 9, "the file that had the name before"
    assert "is up to date" in build(path, out)
    # What the usual build finds in its place is not taken for its own.
    subprocess.run([MDFW, "build", "-f", os.path.join(HELLO, "mdfw.ini"), "-o", out], check=True,
                   stdout=subprocess.DEVNULL)
    assert presses(out) == 0, "still the replaced one"
    assert "not one of mdfw.ini's sources" in build(path, out, 1, "firmware/other.c")
    assert "is missing" in build(path + "x", out, 1) and "another name" in build(path, usual, 1)
    with open(usual, "rb") as f:
        assert f.read() == before, "the usual build changed"


def check_links(tmp):
    """Another list of sources, or other flags for the linker, links again."""
    tmp = os.path.join(tmp, "links")
    os.makedirs(tmp)
    for name, text in (("a.c", '#include "mdfw.h"\nconst mdfw_app_t mdfw_app = {.name = "links"};\n'),
                       ("b.c", "int b;\n")):
        with open(os.path.join(tmp, name), "w") as f:
            f.write(text)
    def build(sources, ldflags=""):
        with open(os.path.join(tmp, "mdfw.ini"), "w") as f:
            f.write("[firmware]\nname = links\n[sources]\nfiles = %s\n[compile]\nldflags = %s\n"
                    % (sources, ldflags))
        r = subprocess.run([MDFW, "build", "-f", os.path.join(tmp, "mdfw.ini")],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        assert ("LINK" in r.stdout) != ("up to date" in r.stdout), r.stdout
        return "LINK" in r.stdout, r.returncode
    said = [build("a.c"), build("a.c"), build("a.c\n  b.c"), build("a.c"), build("a.c", "-lnosuchlib")]
    assert said == [(True, 0), (False, 0), (True, 0), (True, 0), (True, 1)], said


def check_ignored(tmp):
    """What mdfw.ini says and nothing reads is named."""
    mdfw, said = load_mdfw(), io.StringIO()
    with open(os.path.join(tmp, "a.c"), "w"):
        pass
    with open(os.path.join(tmp, "x.ini"), "w") as f:
        f.write("[DEFAULT]\nname = d\n[firmware]\nname = a\nnmae = b\n[sources]\nfiles = a.c\n[tiem]\nwork = 1\n[bluetooth]\nx = 1\n[wifi]\n")
    with contextlib.redirect_stderr(said):
        mdfw.Project(os.path.join(tmp, "x.ini"))
    assert [l.split(": ")[3].split(" is ignored")[0] for l in said.getvalue().splitlines()] \
        == ["[firmware] nmae", "[tiem]", "[bluetooth] x"], said.getvalue()


CHECKS = [
    ("PAL", check_plain("pal", 312)),
    ("NTSC", check_plain("ntsc", 262)),
    ("SELECT changes the colour", check_select),
    ("UP restarts the board", check_restart),
    ("the same at every cycle", check_every_cycle),
    ("the build that must fail", check_fails),
    ("a board's own pins", check_board_pins),
    ("which handover.h has the wait", check_handover_header),
    ("a source replaced", check_replace),
    ("what makes it link again", check_links),
    ("what mdfw.ini has and nothing reads", check_ignored),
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
