#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""The board's flash, microSD card, core 1, Wi-Fi and Bluetooth's pads, used by
a firmware's own main() in Stella (tests/parts). The buttons and the LEDs are in
hello_test.py and script_test.py. Needs mdfw stella first, and libslirp for the
radio: without it, those checks are skipped."""
import http.server
import json
import os
import subprocess
import sys
import threading

from run_test import HERE, MDFW, check_all

PARTS = os.path.join(HERE, "parts")
STELLA = ["--stella", os.environ["STELLA"]] if os.environ.get("STELLA") else []
PAGE = b"a page from this computer\n" * 2000  # more than TCP's window
NOT_READY = 3  # FR_NOT_READY


def run(tmp, name, *options, app="parts", frames=100, sd=None, args=(), cwd=None):
    """(the firmware's variables, what was said)"""
    report = os.path.join(tmp, name + ".json")
    cmd = [MDFW, "run", *STELLA, "--headless", "--timeout", "60", "--tv", "pal",
           "--frames", str(frames), "--report", report, *args]
    for o in options:
        cmd += ["-O", o]
    if sd:
        cmd += ["--sd", sd]
    if app:
        cmd.append(os.path.join(PARTS, "build", app + ".mdfw"))
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, cwd=cwd or tmp)
    assert r.returncode == 0, "status %d:\n%s" % (r.returncode, r.stdout)
    with open(report) as f:
        j = json.load(f)
    assert j["ram"][0] == 0xA5 and set(j["lines"][2:]) == {312}, "the program did not run on"
    # The report's numbers have no sign
    return {k: n - (1 << 32) if k[:2] == "s_" and n >> 31 else n
            for k, n in j["variables"].items()}, r.stdout


def card(tmp, name):
    folder = os.path.join(tmp, name)
    os.makedirs(folder)
    with open(os.path.join(folder, "hello.txt"), "w") as f:
        f.write("hello, card")
    return folder


def check_card(tmp):
    sd = card(tmp, "card")
    v, _ = run(tmp, "with-card", sd=sd)
    assert (v["s_mount"], v["s_read"], v["s_read_bytes"], v["s_write"], v["s_free"]) \
        == (0, 0, 11, 0, 0), v
    assert v["s_entries"] == 2 and v["s_drivers"] == 0, v
    with open(os.path.join(sd, "out", "run.txt")) as f:
        assert f.read() == "run 0\n"


def check_no_card(tmp):
    """Nothing is mounted, and nothing written in the folder it runs from."""
    here = os.path.join(tmp, "here")
    os.makedirs(here)
    v, _ = run(tmp, "no-card", cwd=here)
    assert (v["s_mount"], v["s_read"], v["s_write"], v["s_free"]) == (NOT_READY,) * 4, v
    assert v["s_entries"] == 0 and os.listdir(here) == [], (v, os.listdir(here))


def check_flash(tmp):
    """What one run writes the next one finds, in the file that was named."""
    here = os.path.join(tmp, "flash")
    os.makedirs(here)
    for i, options in enumerate((("flash=f.bin", "flash_save=1"), ("flash_save=1", "flash=f.bin"),
                                 ("flash=f.bin",), ("flash=f.bin",))):
        v, _ = run(tmp, "flash%d" % i, *options, cwd=here)
        assert v["s_runs"] == min(i, 2), (i, v)
    assert os.listdir(here) == ["f.bin"], os.listdir(here)
    assert os.path.getsize(os.path.join(here, "f.bin")) == 16 << 20
    v, _ = run(tmp, "blank", cwd=here)
    assert v["s_runs"] == 0, v
    for options, said in ((("flash=g.bin",), "cannot read g.bin: the flash is blank"),
                          (("flash_save=1",), "flash_save has no flash=FILE"), (("flash=f.bin",), None)):
        _, text = run(tmp, "said", *options, cwd=here)
        assert said in text if said else "warning" not in text, text


def check_cores(tmp):
    """2 s: a tick every 100 ms, and core 1 a word every 10."""
    v, _ = run(tmp, "cores")
    assert 19 <= v["s_ticks"] <= 21 and 190 <= v["s_core1"] <= 201, v


def check_builds_and_runs(tmp):
    """With no file named, mdfw.ini's firmware is built and run."""
    here = os.path.join(tmp, "project")
    os.makedirs(here)
    with open(os.path.join(PARTS, "mdfw.ini")) as f:
        ini = f.read()
    ini = ini.replace("../..", os.path.join(HERE, "..")).replace(
        "    parts.c", "    " + os.path.join(PARTS, "parts.c"))
    with open(os.path.join(here, "mdfw.ini"), "w") as f:
        f.write(ini)
    v, said = run(tmp, "built", app=None, cwd=here)
    assert v["s_runs"] == 0 and os.path.exists(os.path.join(here, "build", "parts.mdfw")), said


class Server(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *args):
        pass


def check_wifi(tmp):
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Server) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        v, said = run(tmp, "wifi", "port=%d" % server.server_port, app="radio", frames=300,
                      sd=card(tmp, "wifi-card"))
        server.shutdown()
    assert (v["s_joined"], v["s_http"], v["s_body"]) == (0, 200, len(PAGE)), (v, said)
    assert v["s_mount"] == 0, v


def check_wifi_refused(tmp):
    v, _ = run(tmp, "badauth", "wifi=badauth", app="radio")
    assert v["s_joined"] == -7 and v["s_http"] == 0, v  # PICO_ERROR_BADAUTH


def check_access_point(tmp):
    v, said = run(tmp, "ap", "ap=1", app="radio")
    assert v["s_stations"] == 0 and 'access point "Parts"' in said, (v, said)


def check_pads(tmp):
    pads = os.path.join(tmp, "pads.txt")
    with open(pads, "w") as f:
        f.write("0 0 connect Pad\n500 0 state buttons=0x3 lx=-512\n2000 0 state buttons=0\n"
                "2500 0 disconnect\n")
    for frames, seen in ((60, (1, 3, -512)), (110, (1, 0, -512)), (150, (0, 0, -512))):
        v, _ = run(tmp, "pads", "pads=" + pads, "ap=1", app="radio", frames=frames)
        assert (v["s_pads"], v["s_pad_buttons"], v["s_pad_x"]) == seen, (frames, v)


CHECKS = [
    ("the microSD card", check_card),
    ("no card", check_no_card),
    ("the flash, from a run to the next", check_flash),
    ("a timer and core 1", check_cores),
    ("mdfw run builds what mdfw.ini says", check_builds_and_runs),
]
RADIO = [
    ("the Wi-Fi gets a page", check_wifi),
    ("a network that refuses", check_wifi_refused),
    ("an access point", check_access_point),
    ("Bluetooth's pads", check_pads),
]


def main():
    subprocess.run([MDFW, "build", "-f", os.path.join(PARTS, "mdfw.ini")], check=True,
                   stdout=subprocess.DEVNULL)
    try:
        slirp = subprocess.run(["pkg-config", "--exists", "slirp"]).returncode == 0
    except FileNotFoundError:
        slirp = False
    if slirp:
        subprocess.run([MDFW, "build", "-f", os.path.join(PARTS, "radio.ini")], check=True,
                       stdout=subprocess.DEVNULL)
    else:
        print("parts_test: the radio SKIPPED, without libslirp and pkg-config")
    return check_all("parts_test", CHECKS + (RADIO if slirp else []))


if __name__ == "__main__":
    sys.exit(main())
