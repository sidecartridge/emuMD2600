#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""A run's trace: each access of the 6507, in order, with what kind it is and
where the beam was; what --trace-at leaves in it; a trace that is cut says so;
and a run is the same with one and without. Needs mdfw stella first."""
import json
import os
import resource
import shlex
import signal
import subprocess
import sys

from plugin_test import probe
from run_test import HERE, MDFW, ROM, check_all, png

STELLA = ["--stella", os.environ["STELLA"]] if os.environ.get("STELLA") else []
TRACE, BARS, BUS = (os.path.join(ROM, name) for name in ("trace.bin", "bars-pal.bin", "bus.bin"))

# What the 6502 does in each cycle of trace.asm up to its WSYNC, from its
# documentation: kind, address and value. "??" is what was there before.
START = """
F000 op F000 A2, arg F001 FF
F002 op F002 9A, dummy F003 A2
F003 op F003 A2, arg F004 10
F005 op F005 86, arg F006 81, write 0081 10
F007 op F007 E6, arg F008 81, read 0081 10, write 0081 10, write 0081 11
F009 op F009 BD, arg F00A F8, arg F00B F0, dummy F008 81, read F108 08
F00C op F00C BD, arg F00D 00, arg F00E F1, read F110 10
F00F op F00F 9D, arg F010 80, arg F011 00, dummy 0090 ??, write 0090 10
F012 op F012 85, arg F013 19, write 0019 10
F014 op F014 8D, arg F015 19, arg F016 01, write 0119 10
F017 op F017 9D, arg F018 F8, arg F019 FC, dummy FC08 FF, write FD08 10
F01A op F01A 20, arg F01B 4A, dummy 01FF ??, write 01FF F0, write 01FE 1C, arg F01C F0
F04A op F04A 60, dummy F04B 29, dummy 01FD ??, read 01FE 1C, read 01FF F0, dummy F01C F0
F01D op F01D 2C, arg F01E F8, arg F01F FF, read FFF8 FF
F020 op F020 D0, arg F021 01, dummy F022 EA
F023 op F023 4C, arg F024 FD, arg F025 F1
F1FD op F1FD D0, arg F1FE 02, dummy F1FF EA, dummy F101 01
F201 op F201 4C, arg F202 26, arg F203 F0
F026 op F026 6C, arg F027 4B, arg F028 F0, read F04B 29, read F04C F0
F029 op F029 85, arg F02A 02, write 0002 10
"""


def run(tmp, name, rom, *more, frames=20, trace=True, status=0, after=()):
    """(the trace's rows, the report, the picture, what was said)"""
    path, report, shot = (os.path.join(tmp, name + ext) for ext in (".trace", ".json", ".png"))
    r = subprocess.run([MDFW, "run", *STELLA, "--headless", "--timeout", "60", "--tv", "pal",
                        "--frames", str(frames), "--report", report, "--screenshot", shot,
                        *(["--trace", path] if trace else []), *more, rom, *after],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    assert r.returncode == status, "status %d, not %d:\n%s" % (r.returncode, status, r.stdout)
    if status:
        return path, r.stdout
    with open(report) as f:
        return rows_of(path) if trace else None, json.load(f), png(shot), r.stdout


def rows_of(path):
    with open(path) as f:
        lines = f.read().split("\n")
    assert lines[:2] == ["# emumd2600 trace 1",
                         "# cycle frame line clock kind addr value pc bank"], lines[:2]
    rows = [line.split(" ") for line in lines[2:-2] if line != "# reset"]
    assert lines[2] == "# reset" and lines[-2:] == ["# end %d" % len(rows), ""], lines[-2:]
    assert all(len(r) == 9 for r in rows)
    return [(*map(int, r[:4]), *r[4:]) for r in rows]


def check_start(tmp):
    """Each cycle of the start, and the beam: 3 clocks a cycle, 228 a line."""
    rows, report, _, _ = run(tmp, "start", TRACE)
    assert [r[4:] for r in rows[:2]] == [("read", "FFFC", "00", "-", "0"),
                                         ("read", "FFFD", "F0", "-", "0")], rows[:2]
    assert {r[0] for r in rows[:2]} == {0}, rows[:2]
    want = [(cycle.split(), line[:4]) for line in START.strip().split("\n")
            for cycle in line[5:].split(", ")]
    for n, (((kind, addr, value), pc), row) in enumerate(zip(want, rows[2:]), 1):
        assert row[:6] == (n, 0, n * 3 // 228, n * 3 % 228, kind, addr) and row[7] == pc, (n, row)
        assert value in ("??", row[6]), (n, row)
        assert row[8] == ("0" if addr[0] == "F" else "-"), (n, row)
    # The write to WSYNC is in line 1. The 6507 goes on in the next one.
    assert rows[len(want) + 2][:7] == (153, 0, 2, 3, "op", "F02B", "EA"), rows[len(want) + 2]
    assert rows[-1][0] == report["cycles"], (rows[-1], report["cycles"])


def check_beam(tmp):
    """Each frame and line as the report counts them: VSYNC's are the last ones
    of a frame, and the write that ends it is there too."""
    rows, report, _, _ = run(tmp, "beam", TRACE)
    lines = report["lines"]
    before = [sum(lines[:n]) for n in range(len(lines) + 1)]
    for cycle, frame, line, clock, *_ in rows:
        assert (before[frame] + line) * 228 + clock == cycle * 3, (cycle, frame, line, clock)
    # Every cycle is a line, but for those that the 6507 is stopped by WSYNC.
    for one, two in zip(rows[1:], rows[2:]):
        held = one[4:6] == ("write", "0002")
        assert two[0] == one[0] + 1 or (held and two[3] == 3 and two[2] != one[2]), (one, two)
    ends = [r for r in rows if r[4:7] == ("write", "0000", "00")]
    assert [(r[1], r[2]) for r in ends] == list(enumerate(lines)), ends


def check_no_vsync(tmp):
    """A program with no VSYNC: Stella ends the frames, when it runs the TIA. The
    cycles go on one by one, and the clocks with them."""
    rom = os.path.join(tmp, "none.bin")
    with open(rom, "wb") as f:  # jmp $F000
        f.write((b"\x4c\x00\xf0" + bytes(4096))[:4092] + b"\x00\xf0\x00\xf0")
    rows, report, _, _ = run(tmp, "none", rom, frames=5)
    assert [r[0] for r in rows[2:]] == list(range(1, report["cycles"] + 1))
    assert all(r[3] == r[0] * 3 % 228 for r in rows) and rows[-1][1] == 4, rows[-1]


def check_where(tmp):
    """--trace-at is by A0-A12, and leaves the same lines as they were."""
    every = run(tmp, "all", TRACE)[0]
    for i, (at, wanted) in enumerate((("1FF8", lambda a: a == 0x1FF8),
                                      ("fff8-FFFF,19", lambda a: a >= 0x1FF8 or a == 0x19),
                                      ("0000-0FFF", lambda a: a < 0x1000))):
        rows = run(tmp, "at%d" % i, TRACE, "--trace-at", at)[0]
        assert rows and rows == [r for r in every if wanted(int(r[5], 16) & 0x1FFF)], at


def check_bank(tmp):
    """Two copies in one F8 ROM: it starts in the last, and the BIT goes to the
    first, whose byte is the one that it gets."""
    rom = os.path.join(tmp, "two.f8")
    with open(TRACE, "rb") as f:
        one = bytearray(f.read())
    with open(rom, "wb") as f:
        f.write(bytes(one[:0xFF8]) + b"\x5a" + bytes(one[0xFF9:]) + bytes(one))
    rows = run(tmp, "bank", rom)[0]
    at = next(i for i, r in enumerate(rows) if r[5] == "FFF8")
    assert rows[at][6] == "5A", rows[at]
    cart = [(i, r[8]) for i, r in enumerate(rows) if r[5][0] == "F"]
    assert all(bank == ("1" if i < at else "0") for i, bank in cart), rows[at]
    # A write to a hotspot is made to the bank before it.
    poke = os.path.join(tmp, "poke.f8")
    code = bytes((0x8D, 0xF8, 0xFF, 0x4C, 0x03, 0xF0))  # sta $FFF8, jmp *
    with open(poke, "wb") as f:
        f.write((code + bytes(4096))[:4092] + b"\x00\xf0\x00\xf0")
        f.write((code + bytes(4096))[:4092] + b"\x00\xf0\x00\xf0")
    rows = run(tmp, "poke", poke, frames=2)[0]
    assert [(r[4], r[8]) for r in rows[4:8]] == [("arg", "1"), ("write", "1"), ("op", "0"),
                                                 ("arg", "0")], rows[:8]


def check_reset(tmp):
    """The console's switch: the vector again, by no instruction."""
    rows = run(tmp, "reset", TRACE, after=("--", "-resetat", "10"))[0]
    resets = [i for i, r in enumerate(rows) if r[7] == "-"]
    assert len(resets) == 4 and resets[3] == resets[2] + 1, resets
    assert [rows[i][5] for i in resets] == ["FFFC", "FFFD"] * 2, resets
    assert rows[resets[3] + 1][4:6] == ("op", "F000"), rows[resets[3] + 1]
    # The cycles start again, not the frames. It says so whatever was asked for.
    assert rows[resets[2]][:4] == (0, 10, 0, 0), rows[resets[2]]
    run(tmp, "reset-at", TRACE, "--trace-at", "19", after=("--", "-resetat", "10"))
    with open(os.path.join(tmp, "reset-at.trace")) as f:
        lines = f.read().split("\n")
    assert [i for i, line in enumerate(lines) if line == "# reset"] == [2, 4], lines


def check_same_run(tmp):
    """The same report and picture with a trace and without, plain and .mdfw,
    and the same accesses in both, but for the bank that a .mdfw has not."""
    traces = []
    for name, rom, more in (("plain", BARS, ()), ("board", probe(tmp), ("-O", "rom=" + BARS))):
        with_it, without = run(tmp, name, rom, *more), run(tmp, name, rom, *more, trace=False)
        assert with_it[1:3] == without[1:3], name
        traces.append([r[:8] for r in with_it[0]])
        assert {r[8] for r in with_it[0]} == ({"0", "-"} if name == "plain" else {"-"}), name
    assert traces[0] == traces[1]
    # With all the rest too, and the same file each time.
    files, script = [], os.path.join(tmp, "held.txt")
    with open(script, "w") as f:
        f.write("3 p0 up fire\n")
    for name in ("one", "two", "none"):
        got = run(tmp, name, BARS, "--script", script, "--record", os.path.join(tmp, name + ".avi"),
                  trace=name != "none")
        path = os.path.join(tmp, name + ".trace")
        files.append((got[1:3], open(path, "rb").read() if name != "none" else None))
    assert files[0] == files[1] and files[0][0] == files[2][0]


def check_ended(tmp):
    """The board ends the run: the access that did it is there, and the last line."""
    path, _ = run(tmp, "write", probe(tmp), "-O", "rom=" + BUS, "-O", "mode=drive", status=11)
    assert rows_of(path)[-1][4:8] == ("write", "F700", "5A", "F03A"), rows_of(path)[-1]
    path, _ = run(tmp, "read", probe(tmp), "-O", "rom=" + BARS, "-O", "mode=end", status=16)
    assert rows_of(path)[-1][6] == "--", rows_of(path)[-1]


def check_wrong(tmp):
    for i, at in enumerate(("", "1FF8-", "2000g", "12345", "1FFF-1FF8", "19,,20", "0x19", "19,")):
        _, said = run(tmp, "wrong%d" % i, TRACE, "--trace-at", at, status=3)
        assert "the trace's addresses" in said, said
    _, said = run(tmp, "nowhere/x", TRACE, "--timeout", "60", status=4)
    assert "could not write the trace" in said, said
    r = subprocess.run([MDFW, "run", *STELLA, "--headless", "--tv", "pal", "--trace-at", "19", TRACE],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    assert r.returncode == 1 and "--trace-at says what" in r.stdout, r.stdout


def check_full(tmp):
    """A disk that fills up, as a limit on a file's size: the run ends there."""
    out = os.path.join(tmp, "full.trace")
    said = run(tmp, "full", TRACE, frames=1)[3]
    cmd = shlex.split(next(line for line in said.split("\n") if " -headless " in line))
    for name, value in (("-frames", "100000000"), ("-trace", out), ("-basedir", tmp)):
        cmd[cmd.index(name) + 1] = value

    def limit():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (1 << 20, 1 << 20))
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                       timeout=60, restore_signals=False, preexec_fn=limit)
    assert r.returncode == 4 and "could not write the whole trace" in r.stdout, r.stdout
    with open(out) as f:
        assert "# end" not in f.read()


CHECKS = [
    ("each cycle of a ROM's start", check_start),
    ("the beam, as the report counts", check_beam),
    ("a program with no VSYNC", check_no_vsync),
    ("some addresses", check_where),
    ("the bank", check_bank),
    ("a reset", check_reset),
    ("the same run with a trace and without", check_same_run),
    ("a run that the board ends", check_ended),
    ("addresses and files that cannot be", check_wrong),
    ("a disk that fills up", check_full),
]


if __name__ == "__main__":
    sys.exit(check_all("trace_test", CHECKS, probe))
