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
stops it after N seconds. Anything after `--` goes to Stella as it is.

| Exit status | |
| --- | --- |
| 0 | every frame was run |
| 1, 2 | `mdfw` or Stella could not start: read the message |
| 3 | the ROM is missing, or is not one |
| 4 | the picture could not be saved |
| 5 | told to quit before the last frame |
| 6 | the emulation stopped by itself |
| 124 | `--timeout` |
| 128 + N | stopped by signal N: a crash |

A ROM that shows a red screen still exits with 0: what counts as a pass is for
the caller to decide.

## Checking

```sh
make check         # every check, on this computer
make check-linux   # the same from a clean clone in a Linux container (Docker)
```

The pictures in `tests/rom` are compared by pixels, because each system's zlib
packs a PNG its own way. After changing `tests/rom/bars.asm`,
`tests/run_test.py --store` stores them again: look at them before committing.
