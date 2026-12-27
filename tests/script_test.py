#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""A run's script: what the 6507 reads of the joysticks and the switches in
each frame, the board's buttons and the variables of the example's firmware,
and a message for each line that cannot be read. Needs mdfw stella first."""
import json
import os
import shutil
import subprocess
import sys

from run_test import HERE, MDFW, ROM, check_all, png

INPUTS = os.path.join(ROM, "inputs.bin")
HELLO = os.path.join(HERE, "..", "examples", "hello", "build", "hello.mdfw")
STELLA = ["--stella", os.environ["STELLA"]] if os.environ.get("STELLA") else []


def run(tmp, name, script, rom=INPUTS, frames=60, status=0, args=()):
    """(report, picture's path, what was said)"""
    path, report, shot = (os.path.join(tmp, name + ext) for ext in (".txt", ".json", ".png"))
    with open(path, "w") as f:
        f.write(script)
    r = subprocess.run([MDFW, "run", *STELLA, "--headless", "--timeout", "60", "--tv", "pal",
                        "--frames", str(frames), "--script", path, "--report", report,
                        "--screenshot", shot, rom, *args],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    assert r.returncode == status, "status %d, not %d:\n%s" % (r.returncode, status, r.stdout)
    with open(report) as f:
        return json.load(f), shot, r.stdout


def frames_of(j):
    """{the ROM's frame: (SWCHA, SWCHB, INPT4, INPT5)}, the last 15 whole."""
    ram, count = j["ram"], j["ram"][1]
    assert ram[0] == 0xA5, ram[:2]
    return {n: tuple(ram[16 + n % 16 * 4:20 + n % 16 * 4]) for n in range(count - 15, count)}


SCRIPT = """# frame  what
50 p0 up fire
52 p0
53 p1 left down     # after a comment
54  p1  fire

55 p1
55 console reset
56 console select
57 console
57 tv bw
58 difficulty0 a
58 difficulty1 a
59 tv color
"""
REST = (0xFF, 0x3F, 0x80, 0x80)


def check_inputs(tmp):
    """The ROM's first frame is the run's second: it counts one less."""
    j, shot, _ = run(tmp, "inputs", SCRIPT)
    assert frames_of(j) == {
        **{n: REST for n in range(44, 49)},
        49: (0xEF, 0x3F, 0x00, 0x80), 50: (0xEF, 0x3F, 0x00, 0x80), 51: REST,
        52: (0xF9, 0x3F, 0x80, 0x80), 53: (0xFF, 0x3F, 0x80, 0x00),
        54: (0xFF, 0x3E, 0x80, 0x80), 55: (0xFF, 0x3D, 0x80, 0x80),
        56: (0xFF, 0x37, 0x80, 0x80), 57: (0xFF, 0xF7, 0x80, 0x80),
        58: (0xFF, 0xFF, 0x80, 0x80)}, frames_of(j)
    again, shot2, _ = run(tmp, "again", SCRIPT)
    assert again == j and png(shot) == png(shot2)


def check_directions(tmp):
    """Each direction of each stick, a frame each."""
    names = ("right", "left", "down", "up")
    script = "".join("%d p%d %s\n" % (50 + i, i // 4, names[i % 4]) + ("54 p0\n" if i == 3 else "")
                     for i in range(8))
    seen = frames_of(run(tmp, "directions", script, frames=58)[0])
    assert [seen[49 + i][0] for i in range(8)] == [0xFF ^ 0x80 >> i for i in range(8)], seen


def check_first_frame(tmp):
    """A line for frame 0, the last one of the run, and one that never comes."""
    j, _, _ = run(tmp, "first", "0 p0 left\n19 p0 right\n20 p0 up\n", frames=20)
    seen = frames_of(j)
    assert (seen[17][0], seen[18][0]) == (0xBF, 0x7F), seen
    # The run ends before the ROM's first frame, but not before the board's.
    v = run(tmp, "zero", "0 set s_colour 3\n", rom=HELLO, frames=1)[0]["variables"]
    assert v["s_colour"] == 3, v


def check_held(tmp):
    """Held for longer than Stella's own half second, which was the computer's:
    a windowless run is there after any number of frames. And its options that
    hold something from the start let go of it at frame 30, but the script does not."""
    j, _, _ = run(tmp, "long", "10 p0 up fire\n10 console select\n", frames=6000)
    assert set(frames_of(j).values()) == {(0xEF, 0x3D, 0x00, 0x80)}, frames_of(j)
    j, _, _ = run(tmp, "hold", "10 p1 down\n", frames=36, args=("--", "-holdjoy0", "U"))
    seen = [v[0] for v in frames_of(j).values()]
    at = seen.index(0xFD)
    assert seen == [0xED] * at + [0xFD] * (15 - at) and 29 - (j["ram"][1] - 15) == at, seen


def check_board(tmp):
    """The board's buttons, and a variable written by its name."""
    for name, text, value in (("s_presses", "0x4d", 0x4D), ("s_presses", "-1", 2**32 - 1),
                              ("s_restarted", "1", 1)):
        script = "59 set %s %s\n" % (name, text)
        for frames, seen in ((59, 0), (60, value)):  # frame 59 is the 60th
            v = run(tmp, "set", script, rom=HELLO, frames=frames)[0]["variables"]
            assert v[name] == seen, (script, frames, v)
    j, _, _ = run(tmp, "board", "60 board select\n70 board\n90 set s_presses 0x4d\n"
                  "100 board select down\n110 board\n120 set  s_presses  -1\n"
                  "120 set s_presses 7 # the last\n", rom=HELLO, frames=200)
    v = j["variables"]
    assert (v["s_presses"], v["s_colour"], v["mdfw.buttons"]) == (7, 2, 0), v
    # UP held through the restart that it asks for: one restart.
    j, _, _ = run(tmp, "held", "60 board up\n", rom=HELLO, frames=200)
    assert run(tmp, "held2", "60 board up\n", rom=HELLO, frames=200)[0] == j
    v = j["variables"]
    assert (v["s_restarted"], v["mdfw.buttons"], v["mdfw.emul_led_changes"]) == (1, 2, 3), v
    # And while the console is switched off and on.
    j, _, _ = run(tmp, "off", "60 board select\n", rom=HELLO, frames=200,
                  args=("--", "-resetat", "100"))
    assert (j["variables"]["mdfw.buttons"], j["variables"]["s_presses"]) == (1, 0), j["variables"]


WRONG = (  # rom, the line, what is said of it
    (INPUTS, "x p0", "'x' is not a frame's number"),
    (INPUTS, "-1 p0", "'-1' is not a frame's number"),
    (INPUTS, "1.5 p0", "'1.5' is not a frame's number"),
    (INPUTS, "4294967296 p0", "is not a frame's number"),
    (INPUTS, "20", "'' is not p0, p1, console"),
    (INPUTS, "20 screenshot  # none", "'screenshot' takes a file"),
    (INPUTS, "20 p2 up", "'p2' is not p0, p1, console"),
    (INPUTS, "20 p0 jump", "'jump' is not something to press"),
    (INPUTS, "20 p0 up up", "'up' is there twice"),
    (INPUTS, "20 p0 up down", "cannot go both ways"),
    (INPUTS, "20 p1 left right", "cannot go both ways"),
    (INPUTS, "20 tv", "'tv' takes one word"),
    (INPUTS, "20 difficulty0 a b", "'difficulty0' takes one word"),
    (INPUTS, "20 tv red", "'red' is not something"),
    (INPUTS, "9 p0 up", "its frame is before the last line's"),
    (INPUTS, "20 board up", "only a .mdfw of emuMD2600"),
    (INPUTS, "20 set s_presses 1", "no variable 's_presses'"),
    (HELLO, "20 board fire", "'fire' is not something"),
    (HELLO, "20 set s_presses", "takes a variable's name and its value"),
    (HELLO, "20 set nothing 1", "no variable 'nothing'"),
    (HELLO, "20 set s_presses one", "'one' is not a whole number"),
    (HELLO, "20 set s_presses 12x", "'12x' is not a whole number"),
    (HELLO, "20 set s_restarted 256", "does not fit in 's_restarted'"),
    (HELLO, "20 set s_restarted -129", "does not fit in 's_restarted'"),
)


def check_wrong(tmp):
    for i, (rom, line, why) in enumerate(WRONG):
        j, _, said = run(tmp, "wrong%d" % i, "10 p0\n\n" + line + "\n", rom=rom, status=3)
        assert "wrong%d.txt:3: " % i in said and why in said, (line, said)
        assert j["status"] == 3 and j["frames"] == 0 and why in j["ended"], j
    for path in (os.path.join(tmp, "none.txt"), tmp, ""):  # none, a folder, no name
        r = subprocess.run([MDFW, "run", *STELLA, "--headless", "--tv", "pal", "--frames", "5",
                            "--script", path, INPUTS],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        assert r.returncode == 3 and "cannot read the script" in r.stdout, (path, r.stdout)


def check_captures(tmp):
    """A frame that the script saves is that of a run that ends there, with what
    the same frame's lines change. So are two in a row."""
    def at(n, kind):
        return os.path.join(tmp, "at %d.%s" % (n, kind))
    press = "20 board select\n24 board\n30 set s_colour 0x46\n"
    lines = "".join("%d screenshot %s\n%d  report  %s  # both\n" % (n, at(n, "png"), n, at(n, "json"))
                    for n in (20, 29, 30, 31, 59))
    with open(at(20, "png"), "w") as f:
        f.write("old")
    script = "".join(sorted((press + lines).splitlines(True), key=lambda l: int(l.split()[0])))
    whole, _, _ = run(tmp, "captures", script, rom=HELLO)
    for n in (20, 29, 30, 31, 59):
        j, shot, _ = run(tmp, "alone%d" % n, press, rom=HELLO, frames=n + 1)
        with open(at(n, "json")) as f:
            saved = json.load(f)
        assert saved == j, (n, [k for k in j if j[k] != saved[k]])
        assert png(at(n, "png")) == png(shot), n
    assert saved == whole
    with open(at(29, "json")) as a, open(at(30, "json")) as b:
        a, b = json.load(a), json.load(b)
    assert (a["frames"], b["frames"], b["variables"]["s_colour"]) == (30, 31, 0x46), b["variables"]


def check_never_came(tmp):
    """A frame that the run does not reach leaves no file, an old one neither."""
    late, no = os.path.join(tmp, "old.json"), os.path.join(tmp, "none", "a.png")
    with open(late, "w") as f:
        f.write("old")
    _, _, said = run(tmp, "late", "60 report %s\n" % late, status=4)
    assert "before the end of frame 60, so there is no " + late in said, said
    assert not os.path.exists(late)
    j, _, _ = run(tmp, "no-folder", "10 screenshot %s\n" % no, status=4)
    assert j["status"] == 4 and j["frames"] == 60, j
    with open(late, "w") as f:
        f.write("old")
    _, _, said = run(tmp, "twice", "10 report %s  # one\n20 screenshot %s\n" % (no, no), status=3)
    assert "twice.txt:2: '%s' is another frame's already" % no in said, said
    run(tmp, "bad", "10 report %s\n20 nothing\n" % late, status=3)
    assert not os.path.exists(late)


def check_kept(tmp):
    """Only what the run saves is removed before it: not what a comment names,
    nor the script, nor the ROM."""
    kept, rom, path = (os.path.join(tmp, n) for n in ("kept.json", "rom.bin", "saves.txt"))
    shutil.copy(INPUTS, rom)
    with open(kept, "w") as f:
        f.write("mine")
    run(tmp, "comments", "# report %s\n#10 screenshot %s\n 5 p0 # report %s\n" % (kept, kept, kept))
    other = os.path.join(tmp, "..", os.path.basename(tmp), "kept.json")
    cases = [(path, "the script"), (rom, "the ROM"), (other, kept)]
    if os.path.exists(os.path.join(tmp, "ROM.BIN")):  # a disk that ignores case
        cases.append((os.path.join(tmp, "ROM.BIN"), "the ROM"))
    for name, why in cases:
        with open(path, "w") as f:
            f.write("5 report %s\n10 report %s\n" % (kept, name))
        r = subprocess.run([MDFW, "run", *STELLA, "--headless", "--tv", "pal", "--frames", "20",
                            "--script", path, rom], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        assert r.returncode == 1 and "'%s' is %s" % (name, why) in r.stdout, r.stdout
        assert os.path.exists(path) and os.path.exists(rom)
    with open(kept) as f:
        assert f.read() == "mine"


CHECKS = [
    ("the joysticks and the switches, by frame", check_inputs),
    ("each direction", check_directions),
    ("the first frame and the last", check_first_frame),
    ("what is held for long", check_held),
    ("the board's buttons and a variable", check_board),
    ("the frames that it saves", check_captures),
    ("a frame that never comes", check_never_came),
    ("the files that are not its own", check_kept),
    ("lines that cannot be read", check_wrong),
]


def prepare(tmp):
    subprocess.run([MDFW, "build", "-f", os.path.join(HERE, "..", "examples", "hello", "mdfw.ini")],
                   check=True, stdout=subprocess.DEVNULL)


if __name__ == "__main__":
    sys.exit(check_all("script_test", CHECKS, prepare))
