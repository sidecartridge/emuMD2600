#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""A cartridge with banks, a command channel and an input window, in Stella with
no window: the 2600 program (cart/cart.asm) checks the firmware (cart/cart.c),
and the report says what the firmware got. What must fail does. Needs mdfw
stella first."""
import json
import os
import subprocess
import sys

from run_test import HERE, MDFW, check_all, png

OUT = os.path.join(HERE, "..", "build", "cart")
CHANNEL = ["VCSROM_CHANNEL=1"]
BUILDS = {
    "banks": CHANNEL + ["VCSROM_MASK=1", "VCSROM_PAGEWORK=1"],
    "bytes": CHANNEL + ["VCSROM_PAGEWORK=1"],  # with no drive mask
    "alone": CHANNEL + ["VCSROM_PAGEWORK=1", "CART_ALONE"],
    "timed": CHANNEL + ["VCSROM_MASK=1", "VCSROM_PAGEWORK=1"],
}
# The program sends its byte about 60 us after it goes to bank 0.
TIME = "[time]\nwork = 100\npage = 40\n"

INI = """[firmware]
name = {name}
version = v1.0.0
[sources]
files =
    {here}/cart/cart.c
    {here}/banks/banks.c
    {here}/banks/channel.c
    {here}/../examples/hello/emu/mdfw_app.c
[compile]
include =
    {here}/cart
    {here}/banks
defines =
{defines}
{time}
[variables]
report =
{report}"""
REPORT = ["s_sent", "s_gaps", "s_inputs", "s_works", "s_swcha", "s_fire", "s_swchb",
          "vcsromBanks.switches", "vcsromBanks.strays", "vcsromPageWork.calls",
          "vcsromPageWork.late", "channel_count", "channel_short"]


def build(name, time=""):
    folder = os.path.join(OUT, name)
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, "mdfw.ini"), "w") as f:
        f.write(INI.format(name=name, here=HERE,
                           time=time or TIME * (name == "timed"),
                           defines="".join("    %s\n" % d for d in BUILDS[name]),
                           report="".join("    %s/cart/cart.c: %s\n" % (HERE, v) for v in REPORT)))
    subprocess.run([MDFW, "build", "-f", os.path.join(folder, "mdfw.ini")], check=True,
                   stdout=subprocess.DEVNULL)


def run(tmp, app, *options, tv="pal", frames=120, variant="", script=None):
    """(the ROM's status, sticky and frames; the firmware's variables; picture)"""
    path = os.path.join(tmp, app + tv + variant)
    cmd = [MDFW, "run", "--headless", "--timeout", "240", "--tv", tv, "--frames", str(frames),
           "--report", path + ".json", "--screenshot", path + ".png", "-O", "tv=" + tv]
    if script:
        cmd += ["--script", script]
    for o in options:
        cmd += ["-O", o]
    r = subprocess.run(cmd + [os.path.join(OUT, app, "build", app + ".mdfw")], text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    assert r.returncode == 0, "status %d:\n%s" % (r.returncode, r.stdout)
    with open(path + ".json") as f:
        j = json.load(f)
    assert set(j["lines"][2:]) == {262 if tv == "ntsc" else 312}, j["lines"][:9]
    ram, v = j["ram"], j["variables"]
    assert v["mdfw.contentions"] == 0, v
    assert v["mdfw.declared_time"] == (app == "timed" and "time=0" not in options), v
    return (ram[0], ram[1], ram[2] | ram[3] << 8), v, path + ".png"


def check_right(app, tv="pal"):
    """The program finds nothing wrong, and the firmware got every byte. The
    frame that the run ends in may be half done."""
    def check(tmp):
        (status, sticky, frames), v, _ = run(tmp, app, tv=tv)
        assert (status, sticky) == (0xA5, 0) and frames >= 118, (hex(status), sticky, frames, v)
        assert 0 <= v["s_sent"] - frames <= 1 and 0 <= v["s_sent"] - v["s_inputs"] <= 1, (frames, v)
        assert v["s_gaps"] == 0 and v["channel_short"] == 0, v
        assert v["channel_count"] - 4 * v["s_inputs"] in range(4), v
        banked = app != "alone"
        assert 0 <= v["vcsromBanks.switches"] - 8 * frames * banked <= 8 * banked, (frames, v)
        assert 0 <= v["s_works"] - frames * banked <= banked, (frames, v)
        assert (v["vcsromBanks.strays"], v["vcsromPageWork.late"]) == (0, 0), v
        assert v["vcsromPageWork.calls"] == v["s_works"], v
    return check


def check_wrong(app, option, sticky):
    def check(tmp):
        rom, v, _ = run(tmp, app, option, variant="-" + option.replace("=", "-"), frames=30)
        assert rom[:2] == (0x5A, sticky), (rom, v)
    return check


def check_same(app):
    """Twice, and with the cores woken at every cycle: the same for the 6507."""
    def check(tmp):
        seen = []
        for variant, options in (("-a", ()), ("-b", ()), ("-c", ("every_cycle=1",))):
            rom, v, shot = run(tmp, app, *options, variant=variant, frames=20)
            seen.append((rom, v, png(shot)))
        assert seen[0] == seen[1] == seen[2], [s[:2] for s in seen]
    return check


# A frame, what the script has from it on, and what the firmware gets then:
# both sticks, their fires, and the switches' five bits.
HELD = (
    (0, (), (0xFF, 0xC0, 0x0B)),
    (20, ("p0 left fire", "p1 up", "tv bw", "console reset"), (0xBE, 0x80, 0x02)),
    (40, ("p0 down", "p1 right fire", "tv color", "difficulty0 a", "difficulty1 a",
           "console select"), (0xD7, 0x40, 0xC9)),
)


def check_inputs(tv):
    """What is held, at the last frame before it changes."""
    def check(tmp):
        script = os.path.join(tmp, tv + ".txt")
        with open(script, "w") as f:
            f.write("".join("%d %s\n" % (at, line) for at, lines, _ in HELD for line in lines))
        for (_, _, held), frames in zip(HELD, (20, 40, 60)):
            _, v, _ = run(tmp, "banks", tv=tv, frames=frames, script=script,
                          variant="-%d" % frames)
            seen = v["s_swcha"], v["s_fire"], v["s_swchb"] & 0xCB
            assert seen == held, (frames, seen, held)
    return check


def check_time(app, options, why):
    """It passes in a board that takes no time, and with it ends for `why`."""
    def check(tmp):
        rom, v, _ = run(tmp, app, "time=0", *options, variant="-off", frames=30)
        assert rom[:2] == (0xA5, 0), (rom, v)
        try:
            run(tmp, app, *options, variant="-on", frames=30)
        except AssertionError as e:
            assert str(e).startswith("status 12:") and why in str(e), e
        else:
            raise AssertionError("it passes")
    return check


def check_late(tmp):
    """The program looks for the answer in the next frame, 19,950 us later."""
    for us, right in ((1000, (0xA5, 0)), (20100, (0x5A, 2))):
        rom, v, _ = run(tmp, "banks", "channel.late=%d" % us, variant="-%d" % us, frames=30)
        assert rom[:2] == right, (us, rom, v)


def check_ini(tmp):
    """A project that mdfw makes has the time on, and a misspelt one is told."""
    subprocess.run([MDFW, "init", "--name", "new", tmp], check=True, stdout=subprocess.DEVNULL)
    ini = os.path.join(tmp, "mdfw.ini")
    with open(ini) as f:
        text = f.read()
    assert "\n[time]\nwork = 330 " in text, text
    for line in ("wrok = 1", "work = fast", "work = -1"):
        with open(ini, "w") as f:
            f.write(text.replace("work = 330 ", line))
        r = subprocess.run([MDFW, "build", "-f", ini], text=True, capture_output=True)
        assert r.returncode and "[time] " + line in r.stderr, r.stderr


CHECKS = [
    ("banks, a channel and inputs, PAL", check_right("banks")),
    ("and NTSC", check_right("banks", "ntsc")),
    ("with no drive mask", check_right("bytes")),
    ("a channel with no banks", check_right("alone")),
    ("a wrong bank is found", check_wrong("banks", "wrong=1", 1)),
    ("and with no drive mask", check_wrong("bytes", "wrong=1", 1)),
    ("a byte with no answer is found", check_wrong("banks", "deaf=1", 2)),
    ("a byte that the board never hears", check_wrong("banks", "channel.late=never", 2)),
    ("a byte that it hears late", check_late),
    ("a board that takes time, PAL", check_right("timed")),
    ("and NTSC", check_right("timed", "ntsc")),
    ("a byte sent during a page work", check_wrong("timed", "time.page=80", 2)),
    ("two bytes read half written", check_time("timed", ("two=1", "time.work=20100"), "$FFE2 and $FFE1")),
    ("a start too late for a cold console", check_time("timed", ("rest=15",), "a cold console")),
    ("[time] in mdfw.ini", check_ini),
    ("the same every time", check_same("banks")),
    ("the same with time", check_same("timed")),
    ("the same with no banks", check_same("alone")),
    ("the joysticks and switches, PAL", check_inputs("pal")),
    ("the joysticks and switches, NTSC", check_inputs("ntsc")),
]


def main():
    for name in BUILDS:
        build(name)
    return check_all("cart_test", CHECKS)


if __name__ == "__main__":
    sys.exit(main())
