#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""mdfw run --record: a film of rom/film.asm, whose tone and bright screen come
and go together, read back frame by frame. Needs mdfw stella first."""
import array
import json
import os
import signal
import struct
import subprocess
import sys
import time

from run_test import MDFW, ROM, check_all, png

STELLA = ["--stella", os.environ["STELLA"]] if os.environ.get("STELLA") else []
FRAMES = 100
LINES = {"pal": 312, "ntsc": 262}


def mdfw(tv, avi, *args):
    return [MDFW, "run", *STELLA, "--tv", tv, "--timeout", "60", "--record", avi, *args,
            os.path.join(ROM, "film-%s.bin" % tv)]


def record(tv, avi, *args, status=0):
    r = subprocess.run(mdfw(tv, avi, "--headless", "--frames", str(FRAMES), *args),
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    assert r.returncode == status, "status %d:\n%s" % (r.returncode, r.stdout)
    return r.stdout


def film(path):
    """An AVI's (microseconds a frame, samples a second, PNGs, each frame's
    samples), with all its sizes, counts and its index checked."""
    data = open(path, "rb").read()
    size = lambda at: struct.unpack_from("<I", data, at)[0]
    assert data[:4] == b"RIFF" and data[8:16] == b"AVI LIST" and size(4) == len(data) - 8
    movi = 20 + size(16)
    assert data[movi:movi + 4] == b"LIST" and data[movi + 8:movi + 12] == b"movi"
    end = movi + 8 + size(movi + 4)
    us, _, _, flags, frames, _, streams, _, width, height = struct.unpack_from("<10I", data, 32)
    assert flags & 0x10 and streams == 2
    chunks, at = [], movi + 12
    while at < end:
        chunks.append((data[at:at + 4], at - movi - 8, size(at + 4)))
        at += 8 + size(at + 4) + (size(at + 4) & 1)
    assert at == end and data[end:end + 4] == b"idx1" and size(end + 4) == 16 * len(chunks)
    index = [struct.unpack_from("<4sIII", data, end + 8 + 16 * i) for i in range(len(chunks))]
    assert [(name, where, n) for name, _, where, n in index] == chunks, "the index is wrong"

    get = lambda kind: [data[movi + 16 + w:movi + 16 + w + n] for k, w, n in chunks if k == kind]
    pictures = get(b"00dc")
    sounds = [array.array("h", s) for s in get(b"01wb")]
    if sys.byteorder == "big":
        for s in sounds:
            s.byteswap()
    # Each stream's header: its rate is the second over the first
    heads = [i for i in range(movi) if data[i:i + 4] == b"strh"]
    (scale, rate, _, length), (block, bytes_s, _, samples) = \
        [struct.unpack_from("<4I", data, i + 28) for i in heads]
    assert (scale, rate, length) == (us, 1000000, len(pictures)) and frames == len(pictures)
    assert block == 4 and samples == sum(map(len, sounds)) // 2
    for p in pictures:
        assert struct.unpack_from(">II", p, 16) == (width, height)
    return us, bytes_s // 4, pictures, sounds


def check_film(tv):
    def check(tmp):
        avi, shot, report = (os.path.join(tmp, tv + e) for e in (".avi", ".png", ".json"))
        record(tv, avi, "--screenshot", shot, "--report", report)
        us, rate, pictures, sounds = film(avi)
        with open(report) as f:
            lines = json.load(f)["lines"]
        assert len(pictures) == len(sounds) == FRAMES == len(lines)
        assert set(lines[2:]) == {LINES[tv]}
        # Two samples a scanline, for two speakers, and a length that fits them
        assert [len(s) for s in sounds] == [4 * n for n in lines], [len(s) for s in sounds]
        assert abs(us * rate / 1e6 - 2 * sum(lines) / FRAMES) < 0.1, (us, rate)

        def pixels(data):
            one = os.path.join(tmp, tv + "-one.png")
            with open(one, "wb") as f:
                f.write(data)
            return png(one)

        assert pixels(pictures[-1]) == png(shot), "the last frame is not the screenshot"
        for i in range(4, FRAMES):
            # The frame is all of one colour, and its sound swings or does not:
            # the filter takes some time to rest, so by its fastest change.
            middle = sounds[i][len(sounds[i]) // 2 & ~1:]
            loud = max(abs(a - b) for a, b in zip(middle[2:], middle)) > 500
            if i % 5 == 0 or i % 16 in (15, 0, 1):
                w, h, rgb = pixels(pictures[i])
                bright = rgb[3 * (w * (h // 2) + w // 2)] > 128
                assert bright == loud, "frame %d: bright %s, loud %s" % (i, bright, loud)
            assert middle[0::2] == middle[1::2], "one speaker differs"
        louds = [max(s) - min(s) > 1000 for s in sounds]
        assert True in louds and False in louds, "the sound does not change"
    return check


def check_twice(tmp):
    both = [os.path.join(tmp, "twice%d.avi" % i) for i in (1, 2)]
    for avi in both:
        record("pal", avi)
    a, b = (open(avi, "rb").read() for avi in both)
    assert a == b, "two runs, two films"


def check_unwritable(tmp):
    said = record("pal", os.path.join(tmp, "none", "x.avi"), status=4)
    assert "could not write the recording" in said, said


def check_not_started(tmp):
    script, avi = os.path.join(tmp, "bad.txt"), os.path.join(tmp, "bad.avi")
    with open(script, "w") as f:
        f.write("not a frame\n")
    record("pal", avi, "--script", script, status=3)
    assert not os.path.exists(avi), "a film of nothing"


def stop(tmp, name, sig, *args, env=None):
    """Stop a run, once its film grows, and return (its film, what it said)."""
    avi = os.path.join(tmp, name + ".avi")
    p = subprocess.Popen(mdfw("pal", avi, *args), stdout=subprocess.PIPE, text=True,
                         stderr=subprocess.STDOUT, env=env, start_new_session=True,
                         # A shell gives its background jobs SIGINT ignored.
                         preexec_fn=lambda: signal.signal(signal.SIGINT, signal.SIG_DFL))
    try:
        until = time.time() + 30
        while not os.path.exists(avi) or os.path.getsize(avi) < 100000:
            assert p.poll() is None and time.time() < until, "it does not record"
            time.sleep(0.05)
    finally:
        if p.poll() is None:
            os.killpg(p.pid, sig)
        said = p.communicate()[0]
    return avi, said


def check_quit(tmp):
    avi, _ = stop(tmp, "quit", signal.SIGINT, "--headless", "--frames", "1000000")
    assert len(film(avi)[2]) > 10


def check_window(tmp):
    """The loop that has a window, here on SDL's screen that is not there."""
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               SDL_RENDER_DRIVER="software")
    avi, said = stop(tmp, "window", signal.SIGINT, "--no-user-config", env=env)
    us, rate, pictures, sounds = film(avi)
    assert len(pictures) > 10, said
    assert abs(us * rate / 1e6 - 624) < 30, (us, rate)  # it drops no sound
    assert max(max(s, default=0) for s in sounds) > 1000


CHECKS = [
    ("a film, PAL", check_film("pal")),
    ("a film, NTSC", check_film("ntsc")),
    ("the same film twice", check_twice),
    ("a film that cannot be written", check_unwritable),
    ("no film of a run that does not start", check_not_started),
    ("a run that is told to quit", check_quit),
    ("a run with a window", check_window),
]

if __name__ == "__main__":
    sys.exit(check_all("record_test", CHECKS))
