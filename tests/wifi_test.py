#!/usr/bin/env python3
# Copyright (C) 2026 Neil Rackett
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""The Wi-Fi example in Stella with no window, against a web server of this
test's own: joining, DHCP, pages both ways, a reset, and what fails. Needs
mdfw stella first, and libslirp: without it there is nothing to check. With
WIFI_TEST_INTERNET=1 it looks a name up and fetches from the internet too.

  wifi_test.py             the checks
  wifi_test.py --store     store the pictures, to look at before committing
"""
import fcntl
import http.client
import json
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

from run_test import HERE, MDFW, check_all, png

WIFI = os.path.join(HERE, "..", "examples", "wifi")
PICTURE = os.path.join(WIFI, "wifi-pal.png")
NTSC_404 = os.path.join(WIFI, "wifi-ntsc-404.png")
LINE = b"abcdefghijklmnopqrstuvwxyzabcdefghijklm\n"
PAGES = {
    "/small": (200, b"Hello from this computer\n"),
    "/big": (200, LINE * 1000),  # more than lwIP's window, which it reopens
    "/reset": (200, LINE * 10000),
}


def unacked(s):
    """The bytes sent that the other side has not acknowledged."""
    if sys.platform == "darwin":
        return s.getsockopt(socket.SOL_SOCKET, 0x1024)  # SO_NWRITE
    return struct.unpack("i", fcntl.ioctl(s, 0x5411, b"\0" * 4))[0]  # SIOCOUTQ


def answer(s):
    path = s.recv(4096).split(b" ")[1].decode()
    status, body = PAGES.get(path, (404, b"Not here\n"))
    s.sendall(b"HTTP/1.0 %d Whatever\r\nContent-Length: %d\r\nConnection: close\r\n\r\n"
              % (status, len(body)) + body)
    if path == "/reset":
        # As some servers do: its side closed, then a reset once the client's
        # computer has every byte, while the end is still on its way to the
        # device. It must lose none.
        s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        s.shutdown(socket.SHUT_WR)
        until = time.time() + 5
        while unacked(s) and time.time() < until:
            time.sleep(0.001)
    s.close()


def serve():
    listener = socket.create_server(("127.0.0.1", 0))

    def loop():
        while True:
            s, _ = listener.accept()
            threading.Thread(target=answer, args=(s,), daemon=True).start()

    threading.Thread(target=loop, daemon=True).start()
    return "http://10.0.2.2:%d" % listener.getsockname()[1]


def run(tmp, name, *options, frames=200, tv="pal"):
    report, shot = os.path.join(tmp, name + ".json"), os.path.join(tmp, name + ".png")
    cmd = [MDFW, "run", "--headless", "--timeout", "90", "--tv", tv, "--frames", str(frames),
           "--report", report, "--screenshot", shot]
    for o in options:
        cmd += ["-O", o]
    r = subprocess.run(cmd + [os.path.join(WIFI, "build", "wi-fi.mdfw")], text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    assert r.returncode == 0, "status %d:\n%s" % (r.returncode, r.stdout)
    with open(report) as f:
        j = json.load(f)
    assert j["ram"][0] == 0xA5 and set(j["lines"][2:]) == {262 if tv == "ntsc" else 312}, "the program did not run on"
    v = j["variables"]
    return (v["s_answers"], v["s_status"], v["s_bytes"]), shot, r.stdout


def page(path):
    def check(tmp):
        status, body = PAGES.get(path, (404, b"Not here\n"))
        got, _, said = run(tmp, path[1:], "url=" + SERVER + path)
        assert got == (1, status, len(body)), (got, said)
        assert "joined emuMD2600 as 10.0.2.15" in said, said
        assert body.split(b"\n")[0].decode() in said, said
    return check


def check_picture(tmp):
    _, shot, _ = run(tmp, "picture", "url=" + SERVER + "/small")
    assert png(shot) == png(PICTURE), "not the stored picture"


def check_ntsc(tmp):
    got, shot, said = run(tmp, "ntsc", "url=" + SERVER + "/none", tv="ntsc")
    assert got == (1, 404, 9), (got, said)
    assert png(shot) == png(NTSC_404), "not the stored picture"


def check_select(tmp):
    got, _, said = run(tmp, "select", "url=" + SERVER + "/small", "select=2000,3000", frames=300)
    assert got == (3, 200, 25), (got, said)


def check_own_page(tmp):
    """This computer fetches the device's page, through a forward."""
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    pages, stop = [], threading.Event()

    def browse():
        # One made before the device listens gets no answer
        while not pages and not stop.is_set():
            c = http.client.HTTPConnection("127.0.0.1", port, timeout=0.5)
            try:
                c.request("GET", "/")
                pages.append(c.getresponse().read())
            except (OSError, http.client.HTTPException):
                time.sleep(0.05)
            finally:
                c.close()

    browser = threading.Thread(target=browse)
    browser.start()
    try:
        _, _, said = run(tmp, "own", "url=" + SERVER + "/small", "wifi_forward=tcp:%d:80" % port,
                         frames=1500)
    finally:
        stop.set()
        browser.join()
    assert pages and re.match(rb"Hello from the Multi-device \(pages fetched: \d\)", pages[0]), \
        (pages, said)


def check_refused(tmp):
    got, shot, said = run(tmp, "refused", "wifi=badauth")
    assert got == (0, 0, 0) and "could not join emuMD2600 (error -7)" in said, (got, said)
    assert png(shot) != png(PICTURE)


def check_internet(tmp):
    got, _, said = run(tmp, "internet", "url=http://example.com/", frames=500)
    assert got[:2] == (1, 200), (got, said)


CHECKS = [
    ("a small page", page("/small")),
    ("a page bigger than the window", page("/big")),
    ("a page, then a reset", page("/reset")),
    ("a page that is not there", page("/none")),
    ("the picture", check_picture),
    ("a page that is not there, NTSC", check_ntsc),
    ("SELECT fetches again", check_select),
    ("the device's own page", check_own_page),
    ("a network that refuses", check_refused),
] + ([("a name on the internet", check_internet)] if os.environ.get("WIFI_TEST_INTERNET") else [])


def main():
    global SERVER
    try:
        slirp = subprocess.run(["pkg-config", "--exists", "slirp"]).returncode == 0
    except FileNotFoundError:
        slirp = False
    if not slirp:
        print("wifi_test: SKIPPED, without libslirp and pkg-config")
        return 0
    subprocess.run([MDFW, "build", "-f", os.path.join(WIFI, "mdfw.ini")], check=True,
                   stdout=subprocess.DEVNULL)
    SERVER = serve()
    if sys.argv[1:] != ["--store"]:
        return check_all("wifi_test", CHECKS)
    with tempfile.TemporaryDirectory(prefix="mdfw-test-") as tmp:
        os.replace(run(tmp, "store", "url=" + SERVER + "/small")[1], PICTURE)
        os.replace(run(tmp, "store", "url=" + SERVER + "/none", tv="ntsc")[1], NTSC_404)
    return 0


if __name__ == "__main__":
    sys.exit(main())
