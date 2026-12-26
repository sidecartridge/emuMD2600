#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""An app and Booster on one board (mdfw run --booster), in Stella with no
window: the way there and back, what goes from one to the other, and what must
fail. The app is examples/hello, and Booster examples/booster's stand-in. Needs
mdfw stella first.

  booster_test.py            the checks
  booster_test.py --store    store the pictures, to look at before committing
"""
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

from run_test import HERE, MDFW, check_all, png

EXAMPLES = os.path.join(HERE, "..", "examples")
HELLO = os.path.join(EXAMPLES, "hello")
APP = os.path.join(HELLO, "build", "hello.mdfw")
LATE_APP = os.path.join(HELLO, "build", "hello-fails.mdfw")
BOOSTER = os.path.join(EXAMPLES, "booster", "build", "booster.mdfw")
with open(os.path.join(HELLO, "mdfw.ini")) as ini:
    UUID = re.search(r"^uuid = (\S+)", ini.read(), re.M)[1]
OTHER = "00000000-1111-4222-8333-444444444444"
SETTINGS = 0xFFF000
LINES = {"pal": 312, "ntsc": 262}


def run(tmp, name, *options, app=APP, booster=BOOSTER, tv="pal", frames=60, script=None,
        status=0, args=()):
    """(the report, the last picture, what was said)"""
    report, shot = os.path.join(tmp, name + ".json"), os.path.join(tmp, name + ".png")
    cmd = [MDFW, "run", "--headless", "--timeout", "60", "--tv", tv, "--frames", str(frames),
           "--report", report, "--screenshot", shot]
    if booster:
        cmd += ["--booster", booster]
    if script:
        with open(os.path.join(tmp, name + ".txt"), "w") as f:
            f.write(script)
        cmd += ["--script", f.name]
    for o in options:
        cmd += ["-O", o]
    r = subprocess.run(cmd + [app, *args], cwd=tmp, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, errors="replace")
    assert r.returncode == status, "status %d, not %d:\n%s" % (r.returncode, status, r.stdout)
    if status in (1, 3):
        return None, None, r.stdout
    with open(report) as f:
        return json.load(f), shot, r.stdout


def boards(j):
    """Who runs, after how many changes, and the reads of a silent board."""
    v = j["variables"]
    return v["mdfw.in_booster"], v["mdfw.changes"], v["mdfw.dark_reads"]


def found(j):
    """BOOT_FEATURE as Booster's last start had it."""
    return bytes(j["variables"]["booster.s_found"]).split(b"\0")[0].decode()


def flash(tmp, name, app):
    """A flash with settings that choose `app`."""
    image = bytearray(b"\xff" * (16 << 20))
    for i, (key, value) in enumerate((("MAGICVERSION", "305397761"), ("BOOT_FEATURE", app))):
        entry = key.encode().ljust(30, b"\0") + b"\1" + value.encode().ljust(96, b"\0")
        image[SETTINGS + i * 127:SETTINGS + (i + 1) * 127] = entry
    path = os.path.join(tmp, name)
    with open(path, "wb") as f:
        f.write(image)
    return path


def check_screen(tv):
    """SELECT held at power-on: Booster's screen, and none of the app's."""
    def check(tmp):
        j, shot, _ = run(tmp, "select-" + tv, "select=0+100", tv=tv)
        v = j["variables"]
        assert boards(j) == (1, 1, 0) and v["s_frames"] == 0, v
        assert v["booster.s_frames"] >= 58 and found(j) == UUID, v
        assert set(j["lines"][2:]) == {LINES[tv]}, j["lines"]
        assert png(shot) == png(os.path.join(EXAMPLES, "booster", "booster-%s.png" % tv)), \
            "not the stored picture"
    return check


def check_there_and_back(tv):
    """Three times, each by DOWN in the app and a launch in Booster. The 6507
    reads nothing while the board is silent, and the app is as new."""
    def check(tmp):
        j, shot, said = run(tmp, "trips-" + tv, "select=300", "down=1000,3000,5000", "launch=700",
                            tv=tv, frames=400)
        v = j["variables"]
        assert boards(j) == (0, 6, 0), v
        assert (v["s_colour"], v["s_presses"], v["s_restarted"], v["booster.s_noise"]) == (0, 0, 0, 1), v
        assert said.count("asked for a reboot") == 6 and found(j) == UUID, said
        assert set(j["lines"][-50:]) == {LINES[tv]}, j["lines"]
        assert png(shot) == png(os.path.join(HELLO, "hello-%s.png" % tv)), "not the app's picture"
        again, _, _ = run(tmp, "trips2-" + tv, "select=300", "down=1000,3000,5000", "launch=700",
                          tv=tv, frames=400)
        assert again == j, "not the same twice"
    return check


def check_kept_ram(tmp):
    """The app's own reboot keeps it; Booster between two starts does not."""
    j, _, _ = run(tmp, "own", "select=300", "up=600", frames=50)
    v = j["variables"]
    assert (v["s_restarted"], v["s_colour"]) == (1, 1) and boards(j) == (0, 0, 0), v
    j, _, _ = run(tmp, "between", "select=300", "up=600", "down=1200", "launch=300", frames=120)
    v = j["variables"]
    assert (v["s_restarted"], v["s_colour"]) == (0, 0) and boards(j) == (0, 2, 0), v


def check_power_cut(tmp):
    """Booster's start writes the settings: a sector and 16 pages. The power goes
    at one of them, and the next run, from that flash, says who starts."""
    path = os.path.join(tmp, "cut.bin")
    for n, status, what, writes, booster, feature in (
            (1, 13, "erase of the sector", 0, 0, UUID),   # still the app's
            (2, 13, "page", 1, 1, ""),                    # erased, and no more
            (3, 13, "page", 2, 1, "BOOSTER"),             # its first page has them
            (18, 0, None, 17, 1, "BOOSTER")):             # there are no more
        if os.path.exists(path):
            os.remove(path)
        j, _, said = run(tmp, "cut%d" % n, "flash=" + path, "flash_save=1", "flash.cut=%d" % n,
                         "select=0+100", status=status)
        v = j["variables"]
        assert (v["mdfw.flash_writes"], v["mdfw.slot"]) == (writes, 0), (n, v)
        if what:
            at = 0x10FFF000 + 256 * max(n - 2, 0)
            assert j["board"] == {"code": 13, "why": "the power was cut at flash write %d, the %s "
                                  "at 0x%08x, which is not done" % (n, what, at)}, j["board"]
        with open(path, "rb") as f:
            entry = f.read()[SETTINGS + 127 + 31:][:36]
        assert entry.split(b"\0")[0].strip(b"\xff").decode() == feature, (n, entry)
        j, _, _ = run(tmp, "after%d" % n, "flash=" + path, "settings=0")
        assert boards(j) == (booster, booster, 0), (n, j["variables"])


def check_unread(tmp):
    """An option that neither image asks for is named, and no other: `launch` is
    Booster's alone, and is read only once it starts."""
    _, _, said = run(tmp, "unread", "select=0+100", "luanch=700", "time.slwo=2", "launch=300", "flash_save=0")
    assert [l.split("read the option ")[1] for l in said.splitlines() if "nothing read" in l] \
        == ["luanch=700", "time.slwo=2"], said
    _, _, said = run(tmp, "read", "select=0+100", "launch=700")
    assert "warning" not in said, said
    # Nor is the run over when the console goes off and on.
    _, _, said = run(tmp, "again", "down=1000", "launch=300", "luanch=1", frames=150, args=("--", "-resetat", "20"))
    assert said.count("warning") == 1 and "option luanch=1" in said, said


def check_held(tmp):
    """SELECT held through the restart that DOWN asks for: Booster once, and the
    next launch is the app's."""
    j, _, _ = run(tmp, "held", "down=1000", "select=1010+300", "launch=500", frames=150)
    assert boards(j) == (0, 2, 0) and j["variables"]["s_frames"] > 0, j["variables"]


def check_script(tmp):
    """The board's buttons and Booster's variables, from a run's script."""
    j, _, _ = run(tmp, "script", frames=150,
                  script="20 board down\n30 board\n80 board up\n90 board\n")
    assert boards(j) == (0, 2, 0) and j["variables"]["mdfw.buttons"] == 0, j["variables"]
    j, _, _ = run(tmp, "set", frames=40, script="20 board down\n35 set booster.s_frames 5000\n")
    assert j["variables"]["booster.s_frames"] > 5000, j["variables"]


def check_settings(tmp):
    """The settings choose: Booster with none, and with its own word."""
    for name, option in (("none", "settings=0"), ("word", "flash=" + flash(tmp, "word.bin", "BOOSTER")),
                         ("other", "flash=" + flash(tmp, "other.bin", OTHER))):
        j, _, _ = run(tmp, name, option)
        assert boards(j) == (1, 1, 0) and j["variables"]["s_frames"] == 0, (name, j["variables"])
        assert found(j) == {"none": "", "word": "BOOSTER", "other": OTHER}[name], (name, found(j))
        j, _, _ = run(tmp, name + "-launch", option, "launch=300")
        assert boards(j) == (0, 2, 0) and j["variables"]["s_frames"] > 20, (name, j["variables"])


def check_flash(tmp):
    """What Booster wrote is in the file, and the next run starts there."""
    path = os.path.join(tmp, "saved.bin")
    run(tmp, "save", "flash=" + path, "flash_save=1", "select=0+100")
    with open(path, "rb") as f:
        settings = f.read()[SETTINGS:]
    assert settings[127:139] == b"BOOT_FEATURE" and settings[158:166] == b"BOOSTER\0", settings[:260]
    j, _, _ = run(tmp, "saved", "flash=" + path)
    assert boards(j) == (1, 1, 0) and found(j) == "BOOSTER", j["variables"]
    # And it has no Booster for a run without one.
    j, _, _ = run(tmp, "saved-alone", "flash=" + path, booster=None)
    assert j["variables"]["s_frames"] > 50, j["variables"]


def check_power(tmp):
    """The console off and on while Booster runs: the board starts again, and
    the settings that Booster left send it back there."""
    j, _, said = run(tmp, "power", frames=100, script="20 board down\n30 board\n",
                     args=("--", "-resetat", "60"))
    assert boards(j) == (1, 1, 0) and said.count("entered Booster") == 2, said
    j, _, said = run(tmp, "power2", "select=0+100", "launch=200", frames=120,
                     args=("--", "-resetat", "60"))
    assert boards(j) == (0, 2, 0) and said.count("entered Booster") == 2, said


def check_two_runtimes(tmp):
    """Two files with the same content are two images, with nothing in common."""
    copy = os.path.join(tmp, "copy.mdfw")
    shutil.copy(APP, copy)
    j, _, _ = run(tmp, "copy", "down=300", booster=copy)
    v = j["variables"]
    # The app starts again before it jumps, and serves nothing; the copy finds its
    # uuid chosen, and serves.
    assert boards(j) == (1, 1, 0) and v["s_frames"] == 0 and 35 < v["booster.s_frames"] < 45, v


def check_no_booster(tmp):
    """Without it, the way to Booster is a restart of the example, as the flash
    has none."""
    j, _, _ = run(tmp, "alone", "down=300", booster=None)
    v = j["variables"]
    assert v["s_restarted"] == 1 and "mdfw.changes" not in v, v


def library(tmp, name, text):
    out = os.path.join(tmp, name)
    subprocess.run(shlex.split(os.environ.get("CC", "cc")) + ["-shared", "-fPIC", "-xc", "-", "-o", out],
                   input=text, text=True, check=True)
    return out


def check_refused(tmp):
    link = os.path.join(tmp, "link.mdfw")
    os.symlink(os.path.realpath(APP), link)
    old = library(tmp, "old.mdfw", "int emumd2600_plugin_v1;\n")
    other = library(tmp, "other.mdfw", "static int v[20] = {99};\nint *mdfw_image_v1(void) { return v; }\n")
    text = os.path.join(tmp, "text.mdfw")
    with open(text, "w") as f:
        f.write("no library\n")
    for path, status, why in ((os.path.join(tmp, "none.mdfw"), 1, "no Booster at"),
                              (APP, 3, "the app's own"), (link, 3, "the app's own"),
                              (old, 3, "from before v1.2.0"), (other, 3, "another emuMD2600"),
                              (text, 3, "Booster's image")):
        _, _, said = run(tmp, "refused", booster=path, status=status)
        assert why in said, said
    _, _, said = run(tmp, "rom", app=os.path.join(HERE, "rom", "bars-pal.bin"), status=1)
    assert "goes with an app's .mdfw" in said, said


def check_other_app(tmp):
    """Booster chose an app that is not here: the run says so and ends."""
    j, _, _ = run(tmp, "other-app", "select=0+100", "launch=300", "app=" + OTHER, status=12)
    assert OTHER in j["board"]["why"] and UUID in j["board"]["why"], j["board"]


def check_late(tmp):
    """The 6507 back before the board is, in each direction: it reads a cartridge
    that is not there."""
    for name, app, options in (("late-app", LATE_APP, ("down=300",)),
                               ("late-booster", APP, ("down=300", "launch=300", "wait=4"))):
        report = os.path.join(tmp, name + ".json")
        r = subprocess.run([MDFW, "run", "--headless", "--timeout", "60", "--tv", "pal", "--frames",
                            "60", "--report", report, "--booster", BOOSTER]
                           + [a for o in options for a in ("-O", o)] + [app],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        with open(report) as f:
            j = json.load(f)
        assert boards(j)[2] > 100, (name, r.returncode, j["variables"])


CHECKS = [
    ("Booster's screen, PAL", check_screen("pal")),
    ("Booster's screen, NTSC", check_screen("ntsc")),
    ("there and back three times, PAL", check_there_and_back("pal")),
    ("there and back three times, NTSC", check_there_and_back("ntsc")),
    ("the RAM that a reboot keeps", check_kept_ram),
    ("SELECT held on the way there", check_held),
    ("a script, with Booster", check_script),
    ("the settings choose", check_settings),
    ("the flash goes with the board", check_flash),
    ("the power is cut at a flash write", check_power_cut),
    ("an option that nothing reads", check_unread),
    ("the power off and on in Booster", check_power),
    ("two images share nothing", check_two_runtimes),
    ("no Booster", check_no_booster),
    ("a Booster that cannot be used", check_refused),
    ("another app launched", check_other_app),
    ("the 6507 back too soon", check_late),
]


def main():
    for ini in ("hello/mdfw.ini", "hello/mdfw-fails.ini", "booster/mdfw.ini"):
        subprocess.run([MDFW, "build", "-f", os.path.join(EXAMPLES, ini)], check=True,
                       stdout=subprocess.DEVNULL)
    if sys.argv[1:] != ["--store"]:
        return check_all("booster_test", CHECKS)
    with tempfile.TemporaryDirectory(prefix="mdfw-test-") as tmp:
        for tv in ("pal", "ntsc"):
            os.replace(run(tmp, tv, "select=0+100", tv=tv)[1],
                       os.path.join(EXAMPLES, "booster", "booster-%s.png" % tv))
    return 0


if __name__ == "__main__":
    sys.exit(main())
