#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""mdfw run with no window: the picture, the same one twice, and an exit
status of its own for each way to fail. Needs mdfw stella first.

  run_test.py            the checks
  run_test.py --store    store the pictures, to look at before committing
"""
import concurrent.futures
import os
import signal
import struct
import subprocess
import sys
import tempfile
import time
import zlib

HERE = os.path.dirname(os.path.realpath(__file__))
MDFW = os.path.join(HERE, "..", "tools", "mdfw")
ROM = os.path.join(HERE, "rom")


def png(path):
    """(width, height, pixels) of an 8-bit RGB or RGBA PNG, alpha dropped:
    pictures are compared by pixels, as each zlib packs them its own way."""
    data = open(path, "rb").read()
    i, body, head = 8, b"", None
    while i < len(data):
        n, kind = struct.unpack(">I4s", data[i:i + 8])
        if kind == b"IHDR":
            head = struct.unpack(">IIBBBBB", data[i + 8:i + 8 + n])
        elif kind == b"IDAT":
            body += data[i + 8:i + 8 + n]
        i += n + 12
    w, h, depth, colour, _, _, interlace = head
    assert depth == 8 and colour in (2, 6) and not interlace, head
    bpp = 3 if colour == 2 else 4
    raw, stride, prev, out = zlib.decompress(body), w * bpp, bytes(w * bpp), bytearray()
    for y in range(h):
        filt = raw[y * (stride + 1)]
        row = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = row[x - bpp] if x >= bpp else 0
            b, c = prev[x], prev[x - bpp] if x >= bpp else 0
            if filt == 4:
                p = a + b - c
                add = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            else:
                add = (0, a, b, (a + b) // 2)[filt]
            row[x] = (row[x] + add) & 255
        prev = row
        out += bytes(v for x, v in enumerate(row) if x % bpp < 3)
    return w, h, bytes(out)


def run(*args):
    r = subprocess.run([MDFW, "run", "--headless", "--timeout", "60", *args],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return r.returncode, r.stdout


def picture(tmp, tv, n):
    out = os.path.join(tmp, "%s-%d.png" % (tv, n))
    rc, said = run("--tv", tv, "--frames", "60", "--screenshot", out,
                   os.path.join(ROM, "bars-%s.bin" % tv))
    assert rc == 0, said
    return out


def check_picture(tmp, tv):
    a, b = picture(tmp, tv, 1), picture(tmp, tv, 2)
    assert open(a, "rb").read() == open(b, "rb").read(), "two runs, two pictures"
    assert png(a) == png(os.path.join(ROM, "bars-%s.png" % tv)), "not the stored picture"


def check_other_tv(tmp):
    """The comparison can fail: the PAL picture is not the NTSC one."""
    assert png(os.path.join(ROM, "bars-pal.png")) != png(os.path.join(ROM, "bars-ntsc.png"))


def expect(status, *args):
    def check(tmp):
        rc, said = run(*[a.replace("TMP", tmp) for a in args])
        assert rc == status, "status %d, not %d:\n%s" % (rc, status, said)
    return check


def check_quit(tmp):
    log = os.path.join(tmp, "quit.log")
    with open(log, "w") as f:
        # A shell gives its background jobs SIGINT ignored: undo that.
        p = subprocess.Popen([MDFW, "run", "--headless", "--tv", "pal", "--frames", "100000000",
                              "--timeout", "60", PAL], stdout=f, stderr=f, start_new_session=True,
                             preexec_fn=lambda: signal.signal(signal.SIGINT, signal.SIG_DFL))
        time.sleep(4)
        os.killpg(p.pid, signal.SIGINT)  # as Ctrl-C does, to both
        assert p.wait() == 5, "status %d:\n%s" % (p.returncode, open(log).read())


PAL = os.path.join(ROM, "bars-pal.bin")
CHECKS = [
    ("PAL picture", lambda tmp: check_picture(tmp, "pal")),
    ("NTSC picture", lambda tmp: check_picture(tmp, "ntsc")),
    ("the two pictures differ", check_other_tv),
    ("no TV said", expect(1, PAL)),
    ("no ROM file", expect(3, "--tv", "pal", "TMP/none.bin")),
    ("not a ROM", expect(3, "--tv", "pal", os.path.join(HERE, "run_test.py"))),
    ("a picture that cannot be saved",
     expect(4, "--tv", "pal", "--frames", "5", "--screenshot", "TMP/none/x.png", PAL)),
    ("a run that takes too long",
     expect(124, "--tv", "pal", "--frames", "100000000", "--timeout", "3", PAL)),
    ("Ctrl-C before the last frame", check_quit),
]


def check_all(title, checks, prepare=None):
    failed = 0
    with tempfile.TemporaryDirectory(prefix="mdfw-test-") as tmp:
        if prepare:
            prepare(tmp)
        with concurrent.futures.ThreadPoolExecutor(3) as pool:
            jobs = [(name, pool.submit(check, tmp)) for name, check in checks]
            for name, job in jobs:
                try:
                    job.result()
                    print("  ok      %s" % name)
                except Exception as e:  # whatever it is, the check failed
                    failed += 1
                    print("  FAILED  %s: %s: %s" % (name, type(e).__name__, e))
    print("%s: %s" % (title, "%d FAILED" % failed if failed else "OK"))
    return 1 if failed else 0


def main():
    if sys.argv[1:] != ["--store"]:
        return check_all("run_test", CHECKS)
    with tempfile.TemporaryDirectory(prefix="mdfw-test-") as tmp:
        for tv in ("pal", "ntsc"):
            os.replace(picture(tmp, tv, 0), os.path.join(ROM, "bars-%s.png" % tv))
    return 0


if __name__ == "__main__":
    sys.exit(main())
