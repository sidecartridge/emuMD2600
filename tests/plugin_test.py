#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stella's side of a .mdfw: every bus cycle reaches the board, and its answer
reaches the 6507. The board is tests/plugin/probe.c, a few lines of C with
no firmware. Needs mdfw stella first."""
import json
import os
import shlex
import subprocess
import sys

from run_test import HERE, MDFW, ROM, check_all, png

PAL, NTSC = (os.path.join(ROM, "bars-%s.bin" % tv) for tv in ("pal", "ntsc"))
BUS = os.path.join(ROM, "bus.bin")


def probe(tmp, name="probe", *flags):
    out = os.path.join(tmp, name + ".mdfw")
    if not os.path.exists(out):
        subprocess.run(shlex.split(os.environ.get("CC", "cc")) +
                       ["-std=gnu11", "-O1", "-Wall", "-Wextra", "-fPIC", "-shared", *flags,
                        "-I" + os.path.join(HERE, "..", "include"),
                        os.path.join(HERE, "plugin", "probe.c"), "-lpthread", "-o", out],
                       check=True)
    return out


def run(tmp, name, rom, *options, tv="pal", frames=60, plugin=None, status=0, args=()):
    """(report, picture's path, what was said)"""
    report, shot = (os.path.join(tmp, name + ext) for ext in (".json", ".png"))
    cmd = [MDFW, "run", "--headless", "--timeout", "60", "--tv", tv, "--frames", str(frames),
           "--report", report, "--screenshot", shot]
    for o in ("rom=" + rom,) + options:
        cmd += ["-O", o]
    r = subprocess.run(cmd + [plugin or probe(tmp), *args], stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, errors="replace")
    assert r.returncode == status, "status %d, not %d:\n%s" % (r.returncode, status, r.stdout)
    return (json.load(open(report)) if os.path.exists(report) else None), shot, r.stdout


def check_same_as_rom(tmp, tv, lines, clock):
    rom = os.path.join(ROM, "bars-%s.bin" % tv)
    report, shot, said = run(tmp, "same-" + tv, rom, tv=tv)
    assert png(shot) == png(os.path.join(ROM, "bars-%s.png" % tv)), "not the plain ROM's picture"
    assert "power on: cycle 0, clock %d, seed 1\n" % clock in said, said
    assert said.count("power on") == 1 and said.count("power off") == 1, said
    assert report["status"] == 0 and report["frames"] == 60, report
    assert set(report["lines"][2:]) == {lines}, report["lines"]
    assert report["ram"][0] == 0xA5, report["ram"][0]
    # The ROM's own count of the frames it finished.
    assert report["ram"][2] in (58, 59, 60), report["ram"][2]


def trace_of(tmp, name, *options, rom=BUS, **more):
    path = os.path.join(tmp, name + ".trace")
    report, _, said = run(tmp, name, rom, "trace=" + path, *options, frames=3, **more)
    rows = [l.split() for l in open(path) if not l.startswith("power")]
    return report, [(int(c), int(a, 16), int(d, 16), k) for c, a, d, k in rows], said


def check_cycles(tmp):
    """The cycles of bus.asm, one by one, against the 6507's own rules."""
    report, t, _ = trace_of(tmp, "cycles", "mode=bus")
    assert [(a, k) for _, a, _, k in t[:3]] == [(0x1FFC, "r"), (0x1FFD, "r"), (0x1000, "r")], t[:3]
    assert [c for c, *_ in t[:3]] == [0, 1, 2], t[:3]
    # Only a write to WSYNC is followed by a jump.
    jumps = [(b[0] - a[0], a[1], a[3]) for a, b in zip(t, t[1:]) if b[0] - a[0] != 1]
    assert jumps and all(1 < n <= 76 and at == 2 and k == "w" for n, at, k in jumps), jumps
    at = [(a, k) for _, a, _, k in t]

    def cycles(addr, count):  # the rows from the first access to addr
        i = next(i for i, row in enumerate(t) if row[1] == addr)
        return [(a, d, k) for _, a, d, k in t[i:i + count]]

    # sta $81, then inc $81: read, the old value written back, the new one.
    i = at.index((0x81, "r"))
    assert [(a, d, k) for _, a, d, k in t[i:i + 3]] == [
        (0x81, 0x12, "r"), (0x81, 0x12, "w"), (0x81, 0x13, "w")], t[i:i + 3]
    # lda table-8,x across a page: the dummy read, 256 below.
    assert [a for a, _, _ in cycles(0x1304, 2)] == [0x1304, 0x1404]
    # The stack is on page 1, and a pull reads it once before.
    assert (0x1FF, 0x5A, "w") in cycles(0x1FF, 1), cycles(0x1FF, 1)
    ram = report["ram"]
    want = {2: 0x13, 3: 0x99, 0x10: 0x0F, 4: 0x0F, 5: 0xF8, 6: 0x3C, 7: 0x3C, 8: 0xF5, 9: 0x5A, 0: 0xA5}
    got = {i: ram[i] for i in want}
    assert got == want, got


def check_flip(tmp):
    """The picture can fail: one wrong bit served, in the bars' pattern."""
    with open(PAL, "rb") as f:
        at = f.read().index(bytes((0x18, 0x3C, 0x7E, 0xFF)))
    _, shot, _ = run(tmp, "flip", PAL, "flip=%d" % at)
    assert png(shot) != png(os.path.join(ROM, "bars-pal.png"))


def check_variables(tmp):
    """By their size: numbers, or else bytes."""
    report, _, _ = run(tmp, "variables", PAL, frames=3)
    v = report["variables"]
    assert list(v) == ["one", "four", "next", "some"], v
    assert (v["one"], v["four"], v["some"]) == (0xFE, 0x12345678, [1, 2, 3]), v
    assert 2 * 312 * 76 < v["next"] < 4 * 313 * 76, v


def ended(name, rom, mode, code, why, says=None, args=()):
    def check(tmp):
        report, _, said = run(tmp, name, rom, "mode=" + mode, status=code, args=args)
        assert report["board"] == {"code": code, "why": why}, report["board"]
        assert report["status"] == code and (says or why) in said, said
        if mode == "end":  # at that bus call, which a WSYNC can delay by a line
            assert 0 <= report["cycles"] - 99990 < 100, report["cycles"]
            # In the middle of a frame. The ROM's start writes RSYNC, which
            # ends a line early: the clocks of one whole run say by how much.
            whole = run(tmp, "whole", rom)[0]
            lost, at = (r["cycles"] * 3 - r["end"]["clock"] -
                        228 * (sum(r["lines"]) + r["end"]["scanline"]) for r in (whole, report))
            assert lost == at and report["end"]["scanline"] > 0, (whole["end"], report["end"])
        assert report["cartridge"] == {"type": "MDFW", "detected": False}, report["cartridge"]
    return check


def refused(name, words, build=None, options=()):
    def check(tmp):
        _, _, said = run(tmp, name, PAL, *options, plugin=build and build(tmp), status=3)
        assert words in said, said
    return check


def not_a_library(tmp):
    path = os.path.join(tmp, "text.mdfw")
    with open(path, "w") as f:
        f.write("not a library\n")
    return path


def for_the_st(tmp):
    """A library with EmuMD's entry point in place of ours."""
    return probe(tmp, "st", "-Demumd2600_plugin_v1=emumd_plugin_v1")


def check_reset(tmp):
    """The console switched off and on in the middle: so is the board, and its
    cycles go on from where they were."""
    path = os.path.join(tmp, "reset.trace")
    _, shot, said = run(tmp, "reset", PAL, "trace=" + path, args=("--", "-resetat", "20"))
    assert said.count("power on") == 2 and said.count("power off") == 2, said
    assert png(shot) == png(os.path.join(ROM, "bars-pal.png"))
    rows = [l.split() for l in open(path)]
    starts = [i for i, row in enumerate(rows) if row[0] == "power"]
    again = int(rows[starts[1]][2])
    assert 19 * 312 * 76 < again < 21 * 312 * 76, again
    for i in starts:  # the reset vector, from the very next cycle
        n = int(rows[i][2])
        assert [(int(r[0]), r[1]) for r in rows[i + 1:i + 4]] == [
            (n, "1FFC"), (n + 1, "1FFD"), (n + 2, "1000")], rows[i:i + 4]


CHECKS = [
    ("PAL: the plain ROM's picture", lambda t: check_same_as_rom(t, "pal", 312, 1182298)),
    ("NTSC: the plain ROM's picture", lambda t: check_same_as_rom(t, "ntsc", 262, 1193182)),
    ("each kind of bus cycle", check_cycles),
    ("one wrong bit shows", check_flip),
    ("a reset in the middle", check_reset),
    ("the variables, in the report", check_variables),
    ("contention ends the run", ended("drive", BUS, "drive", 11,
                                      "the board and the 6507 both drove the bus")),
    ("the board ends the run", ended("end", PAL, "end", 16, "the probe was asked to")),
    ("a code it may not use", ended("code4", PAL, "code4", 12, "caf\ufffd", "the board ended")),
    ("a board that does not start again", ended(
        "once", PAL, "once", 12, "the board could not start again",
        args=("--", "-resetat", "20"))),
    ("a board that does not start", refused("nostart", "the board could not start",
                                            options=("mode=nostart",))),
    ("a file that is no library", refused("text", "not a .mdfw this computer can load",
                                          not_a_library)),
    ("a .mdfw for the ST", refused("st", "not an Atari 2600 .mdfw", for_the_st)),
    ("another version of the interface", refused(
        "abi", "version 99 of the interface", lambda t: probe(t, "abi", "-DPROBE_ABI=99"))),
]

if __name__ == "__main__":
    sys.exit(check_all("plugin_test", CHECKS, probe))
