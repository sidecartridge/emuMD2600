# emuMD2600 developer guide

emuMD2600 runs a ROM in its own build of [Stella](https://stella-emu.github.io),
with a window or without one, the same way every time. Running an Atari 2600
Multi-device firmware beside the ROM is being built on top of it.

## Building Stella

You need git, make, a C++20 compiler, pkg-config, SDL2, libpng and Python 3:

```sh
xcode-select --install; brew install sdl2 libpng pkg-config   # macOS
sudo apt install git make g++ pkg-config libsdl2-dev libpng-dev python3   # Linux, and WSL2 on Windows
```

```sh
make stella
```

It is Stella 7.0 with our changes, from the commit named in
`stella/build-stella.sh`. It is kept in `~/.cache/emumd2600`, one folder per
commit, and leaves any other Stella you have alone.

| Variable | |
| --- | --- |
| `JOBS=4` | fewer compiles at a time |
| `STELLA_GIT=/path/to/clone` | fetch from another repository, for work on the fork |
| `STELLA_COMMIT=<hash>` | build another commit |
| `EMUMD2600_CACHE=<folder>` | keep it somewhere else |

`tools/mdfw stella --list` shows what is in the cache, and `--prune` deletes
the ones not used for 30 days.

## Running a ROM

```sh
tools/mdfw run --tv pal tests/rom/bars-pal.bin
tools/mdfw run --tv pal --headless --frames 600 --screenshot last.png tests/rom/bars-pal.bin
```

`--tv` is required: Stella guesses the standard by running the ROM first and
then resetting it, which a board on the bus would notice.

`--headless` opens no window and no sound device, does not follow real time,
ignores your Stella settings and uses a fixed random seed, so the same run
gives the same picture. `--log FILE` keeps what Stella says, and `--timeout N`
stops it after N seconds. Anything after `--` goes to Stella as it is:
`-- -resetat 20`, for one, switches the console off and on after frame 20.

| Exit status | |
| --- | --- |
| 0 | every frame was run |
| 1, 2 | `mdfw` or Stella could not start: read the message |
| 3 | the ROM is missing, or is not one |
| 4 | the picture or the report could not be saved |
| 5 | told to quit before the last frame |
| 6 | the emulation stopped by itself |
| 10 | a `.mdfw`'s board jumped to Booster |
| 11 | it drove the bus while the 6507 was writing |
| 12 | its firmware failed |
| 16 to 99 | its firmware ended the run with this code |
| 124 | `--timeout` |
| 128 + N | stopped by signal N: a crash |

A ROM that shows a red screen still exits with 0: what counts as a pass is for
the caller to decide.

`--report FILE`, with `--headless`, saves what happened as JSON: the exit
status and why the run ended, the scanlines of each frame (the first one is
short: the ROM had not started its picture), the console's 128 bytes of RAM
from `$80`, and what the board said if it ended the run.

## Running a .mdfw

A `.mdfw` is the cartridge: a library that Stella asks for its answer on every
bus cycle of the 6507, through `include/emumd2600_plugin.h`. `mdfw build` does
not make one for the Atari 2600 yet. The smallest one is the tests' own, which
serves a ROM file:

```sh
cc -shared -fPIC -Iinclude tests/plugin/probe.c -lpthread -o probe.mdfw
tools/mdfw run --tv pal -O rom=$PWD/tests/rom/bars-pal.bin probe.mdfw
```

| Option | |
| --- | --- |
| `-O KEY=VALUE` | an option of the `.mdfw`'s own; repeat it for more |
| `--sd DIR` | the folder that is its microSD card |
| `-V` | show its debug output |

Stella's saved states, time machine and format changes are off with a `.mdfw`:
its program cannot go back, and it was told the format at power-on. Reloading
the ROM (Ctrl+R) switches the board off and on. With a window,
a board that ends the run leaves you in Stella's debugger, with the reason.

## Checking

```sh
make check         # every check, on this computer
make check-linux   # the same from a clean clone in a Linux container (Docker)
```

The pictures in `tests/rom` are compared by pixels, because each system's zlib
packs a PNG its own way. After changing `tests/rom/bars.asm`,
`tests/run_test.py --store` stores them again: look at them before committing.
