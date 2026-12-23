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
import time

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


def rom_of(tmp, name, code, at=()):
    """A 4 KB ROM with some bytes at $F000, and others where `at` says."""
    rom = bytearray(4096)
    rom[:len(code)] = code
    for address, data in at:
        rom[address - 0xF000:address - 0xF000 + len(data)] = data
    rom[0xFFC:] = b"\x00\xf0\x00\xf0"
    path = os.path.join(tmp, name)
    with open(path, "wb") as f:
        f.write(rom)
    return path


# The opcodes that do not jump nor stop the 6507, the undocumented ones too but
# for five stores whose address depends on their data: how they get to their
# operand, and if they read it, write it, or modify it.
MODES = """
imm r A9 A2 A0 69 E9 C9 E0 C0 29 09 49 0B 2B 4B 6B 8B AB CB EB 80 82 89 C2 E2
zp r A5 A6 A4 65 E5 C5 E4 C4 25 05 45 24 A7 04 44 64
zp w 85 86 84 87
zp m E6 C6 06 26 46 66 07 27 47 67 C7 E7
zpx r B5 B4 75 F5 D5 35 15 55 14 34 54 74 D4 F4
zpx w 95 94
zpx m F6 D6 16 36 56 76 17 37 57 77 D7 F7
zpy r B6 B7
zpy w 96 97
abs r AD AE AC 6D ED CD EC CC 2D 0D 4D 2C AF 0C
abs w 8D 8E 8C 8F
abs m EE CE 0E 2E 4E 6E 0F 2F 4F 6F CF EF
absx r BD BC 7D FD DD 3D 1D 5D 1C 3C 5C 7C DC FC
absx w 9D
absx m FE DE 1E 3E 5E 7E 1F 3F 5F 7F DF FF
absy r B9 BE 79 F9 D9 39 19 59 BF BB
absy w 99
absy m 1B 3B 5B 7B DB FB
indx r A1 61 E1 C1 21 01 41 A3
indx w 81 83
indx m 03 23 43 63 C3 E3
indy r B1 71 F1 D1 31 11 51 B3
indy w 91
indy m 13 33 53 73 D3 F3
imp - 0A 2A 4A 6A 18 38 58 78 B8 D8 F8 AA A8 8A 98 BA 9A E8 C8 CA 88 EA 1A 3A 5A 7A DA FA
push - 48 08
pull - 68 28
"""


def check_opcodes(tmp):
    """Each of them against what the 6507 puts on its bus. The second X and Y
    cross pages, and go round the end of page 0."""
    for x, y in ((0x10, 0x08), (0x30, 0xF0)):
        # $F0 points to the cartridge, to read, and $F2 to the RAM.
        code = bytearray(b"\xa2\xff\x9a\xa9\xd8\x85\xf0\x85\xf2\xa9\xf1\x85\xf1\xa9\x00\x85\xf3")
        want, named = [], {}
        for mode, does, *opcodes in map(str.split, MODES.strip().split("\n")):
            for opcode in opcodes:
                if mode in ("push", "pull"):
                    code += b"\xa2\xff\x9a"
                code += bytes((0xA2, x, 0xA0, y))
                pc, cart, far = 0xF000 + len(code), does == "r", []
                base, pointer = 0xF1D8 if cart else 0x00D8, 0xF0 if cart else 0xF2
                index = x if mode in ("zpx", "absx") else y
                if mode in ("imp", "push", "pull"):
                    args, at = (), None
                    far.append(("dummy", pc + 1))
                    far += {"imp": [], "push": [("write", 0x1FF)],
                            "pull": [("dummy", 0x1FF), ("read", 0x100)]}[mode]
                elif mode == "imm":
                    args, at = (0,), None
                elif mode[:2] == "zp":
                    args, at = (0xD8,), 0xD8
                    if mode != "zp":
                        far, at = [("dummy", 0xD8)], (0xD8 + index) & 0xFF
                elif mode == "indx":
                    args, at = ((pointer - x) & 0xFF,), base
                    far = [("dummy", args[0]), ("read", pointer), ("read", pointer + 1)]
                else:
                    args, at = (base & 0xFF, base >> 8), base
                    if mode == "indy":
                        args, far = (pointer,), [("read", pointer), ("read", pointer + 1)]
                    if mode != "abs":
                        at, before = base + index, base & 0xFF00 | (base + index) & 0xFF
                        if not cart or before != at:
                            far.append(("dummy", before))
                if at is not None:
                    far += [(kind, at) for kind in {"r": ("read",), "w": ("write",),
                                                    "m": ("read", "write", "write")}[does]]
                code += bytes((int(opcode, 16), *args))
                want += [("op", pc)] + [("arg", pc + 1 + i) for i in range(len(args))] + far
                named[pc] = opcode
        end = 0xF000 + len(code)
        rows = run(tmp, "ops%02x" % x, rom_of(tmp, "ops%02x.bin" % x, code + bytes((
            0x4C, end & 0xFF, end >> 8))), frames=1)[0]
        got = [(r[4], int(r[5], 16), named[int(r[7], 16)]) for r in rows[2:]
               if int(r[7], 16) in named]
        pcs, i = sorted(named), -1
        for n, (kind, address) in enumerate(want):
            i += kind == "op"
            assert got[n] == (kind, address, named[pcs[i]]), (n, "%04X" % address, kind, got[n])
        assert len(got) == len(want), (len(got), len(want))


def check_rsync(tmp):
    """RSYNC ends its line at once: 3 clocks later the beam is in the next."""
    code = b"\xa9\x02\x85\x02" + b"\xea" * 8 + b"\x85\x03" + b"\xea" * 90 + b"\x4c\x00\xf0"
    rows = run(tmp, "rsync", rom_of(tmp, "rsync.bin", code), frames=1)[0]
    seen = 0
    for one, two in zip(rows[1:], rows[2:]):
        beam = one[2] * 228 + one[3] + 3
        if one[4:6] == ("write", "0003"):
            beam, seen = (one[2] + 1) * 228, seen + 1
        if one[4:6] != ("write", "0002") and one[1] == two[1]:
            assert two[2] * 228 + two[3] == beam, (one, two)
    assert seen > 10, seen


def check_frame_inside(tmp):
    """LSR's first write leaves VSYNC on and its second ends it, or its first
    does and the second is in the next frame: never the old frame and the new line."""
    for first in (0x02, 0x01):
        code = bytes((0xA2, 0, 0xA9, 2, 0x85, 2, 0x85, 0, 0x85, 2, 0x85, 2, 0x85, 2,
                      0xA9, 0, 0x46, 0, 0x85, 0, 0x85, 2, 0xCA, 0xD0, 0xFB, 0x4C, 0, 0xF0))
        rows, report, _, _ = run(tmp, "lsr", rom_of(tmp, "lsr.bin", code), frames=4)
        beam = [(r[1], r[2], r[3]) for r in rows]
        assert beam == sorted(beam), next(p for p in zip(beam, beam[1:]) if p[0] > p[1])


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
                                      ("0000-0FFF", lambda a: a < 0x1000),
                                      ("1FF8-2019", lambda a: a >= 0x1FF8 or a <= 0x19),
                                      ("1000-3000", lambda a: True))):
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
    # E0 has a bank for each part of the cartridge, and the last one is fixed.
    parts = [bytes((n,)) * 1024 for n in range(8)]
    code = b"\x2c\xe3\xff\xad\x00\xf0\x2c\xe5\xff\xad\x00\xf0\x4c\x0c\xfc"
    parts[7] = (code + bytes(1024))[:1020] + b"\x00\xfc\x00\xfc"
    rom = os.path.join(tmp, "parts.e0")
    with open(rom, "wb") as f:
        f.write(b"".join(parts))
    rows = run(tmp, "parts", rom, frames=2)[0]
    assert [(r[6], r[8]) for r in rows if r[5] == "F000"] == [("03", "3"), ("05", "5")]
    assert {r[8] for r in rows if r[4] in ("op", "arg")} == {"7"}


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
    path, _ = run(tmp, "stop", rom_of(tmp, "stop.bin", b"\xea\x02"), status=6)
    assert rows_of(path)[-1][4:7] == ("op", "F001", "02"), rows_of(path)[-1]
    path = os.path.join(tmp, "quit.trace")
    p = subprocess.Popen([MDFW, "run", *STELLA, "--headless", "--tv", "pal", "--frames", "100000000",
                          "--timeout", "60", "--trace", path, "--trace-at", "2", TRACE],
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
                         preexec_fn=lambda: signal.signal(signal.SIGINT, signal.SIG_DFL))
    while p.poll() is None and not (os.path.exists(path) and os.path.getsize(path) > 10000):
        time.sleep(0.1)
    os.killpg(p.pid, signal.SIGINT)
    assert p.wait() == 5 and rows_of(path), p.returncode


def check_wrong(tmp):
    for i, at in enumerate(("", "1FF8-", "2000g", "12345", "1FFF-1FF8", "19,,20", "0x19", "19,")):
        _, said = run(tmp, "wrong%d" % i, TRACE, "--trace-at", at, status=3)
        assert "the trace's addresses" in said, said
    for name in ("nowhere/x", "."):
        path = os.path.join(tmp, name)
        r = subprocess.run([MDFW, "run", *STELLA, "--headless", "--tv", "pal", "--trace", path, TRACE],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        assert r.returncode == 4, r.stdout
        said = r.stdout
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
    ("each opcode", check_opcodes),
    ("the beam, as the report counts", check_beam),
    ("RSYNC", check_rsync),
    ("a frame that ends inside an instruction", check_frame_inside),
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
