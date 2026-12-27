# emuMD2600: the Atari 2600 Multi-device on your computer

Run the firmware of your [SidecarTridge](https://sidecartridge.com) **Atari 2600
Multi-device** in the [Stella](https://stella-emu.github.io) emulator, with no
board and no console.

**Based on [EmuMD](https://github.com/neilrackett/emumd), by
[Neil Rackett](https://neilrackett.com/atarist).** Neil had the idea, designed it
and built it for the Atari ST. This is that project, taken to the Atari 2600:
[what we owe to Neil](#credits).

| <img src="examples/hello/hello-pal.png" width="320" alt="The word HELLO, twice, on a blue background" /> | <img src="examples/wifi/wifi-pal.png" width="320" alt="The number 200, twice, on a green background" /> |
| --- | --- |
| [`examples/hello`](examples/hello): the firmware serves a ROM, and SELECT changes the colour | [`examples/wifi`](examples/wifi): the firmware fetches a web page and shows its HTTP status |

## Why

Without it, each change to a firmware means building a UF2, putting it on the
board and going to the console to look. With it, you build your firmware's own C
for your computer and see it on the screen, with your usual debugger and tools. And
a run needs no window, so it can be a test that runs by itself.

## How it works

```
 your firmware's C ──> mdfw build ──> app.mdfw ──> Stella
 (main.c and the rest)     │                         │  each bus cycle of the 6507
                           │                         │  asks the .mdfw, which answers
              the runtime stands in for              ▼  as the cartridge would
              the Pico SDK and the board       TV picture, film, report
```

- **`mdfw`** is the command that builds a firmware as a `.mdfw`, and runs it.
- **The runtime** stands in for the Pico SDK and the board's parts.
- **Our Stella** is [a fork of its release 7.0](https://github.com/sidecartridge/stella)
  that has the Multi-device in its cartridge port. `mdfw` builds it apart from any
  other Stella you have.
- **A skill** teaches coding agents to use all this.

## What works

| | |
| --- | --- |
| Serving a ROM | 4 KB, changed live by the firmware, PAL and NTSC |
| Bank switching | F8, F6, F4, EF, DF, BF, JANE, F0, UA, 0840, E0, 3F and FE; the Superchip, FA and CV, with RAM; DPC+ without its ARM code |
| Bus stuffing | the TIA gets the 6507's byte with the zeros of the board's |
| Command channel | the 6507 sends the board bytes, and what the joysticks and switches do |
| Booster | the way from your app to Booster and back, on one board: with [a stand-in](docs/GUIDE.md#booster-and-an-app), or your own build |
| The board | both cores, 16 MB of flash, SELECT, UP and DOWN, both LEDs, reboots |
| microSD card | a folder of your computer |
| Wi-Fi | the firmware's own lwIP code, through your computer's network |
| Bluetooth controllers | Bluepad32, with pads that a script plays |
| Tests | runs with no window, scripts of what is pressed, screenshots, films with sound, a trace of every access of the 6507, and reports of the console's RAM and your firmware's variables |

## What a pass does not prove

- **Timing.** The firmware takes no time here, or [the time that you
  declare](docs/GUIDE.md#time). A run shows that it does the right thing, and that the
  6507 never reads a page half written if the board keeps to those times. Only your
  board says whether it does.
- **The hardware's own code.** This is not an RP2350 emulator, and your `.uf2` is not
  used. The bus engine, PIO and DMA are a model, and the radio is not emulated.

So it saves you most trips to the console, not the last one.

## Getting started

### 1. Install what it needs

#### macOS

Apple's command line tools have the compiler, git, make and Python 3. The rest comes
from [Homebrew](https://brew.sh). We test on an Intel Mac, and on Apple Silicon with no
window: nobody has told us yet how the window, the sound and a joystick go there.

```sh
xcode-select --install
brew install sdl2 libpng pkg-config
```

For firmware that uses Wi-Fi, also:

```sh
brew install libslirp
```

#### Linux

On Ubuntu (we test on 24.04) or Debian:

```sh
sudo apt update
sudo apt install git make g++ pkg-config python3 libsdl2-dev libpng-dev
```

For firmware that uses Wi-Fi, also:

```sh
sudo apt install libslirp-dev libglib2.0-dev
```

Another distribution needs the same: git, make, a C++20 compiler, pkg-config,
Python 3, SDL2 and libpng.

#### Windows

Use WSL2 with Ubuntu, and follow the Linux steps in it. We test it on 24.04 with no
window: nobody has told us yet how the window, the sound and a joystick go there. Clone
in Linux's own folder (`~`): one of Windows' (`/mnt/c`) works too, but the checks take
almost twice as long.

### 2. Get it, and build its Stella

The same on every system. The build is once, and takes some minutes:

```sh
git clone https://github.com/sidecartridge/emuMD2600.git
cd emuMD2600
make stella
```

### 3. Run the example

In a window:

```sh
make -C examples/hello run
```

Or with none, and look at `examples/hello/build/last.png`:

```sh
make
tools/mdfw run --tv pal --headless --frames 300 \
    --screenshot examples/hello/build/last.png examples/hello/build/hello.mdfw
```

Then change [`examples/hello/firmware/main.c`](examples/hello/firmware/main.c), which is
the whole firmware, and run it again.

## Your own firmware

Add emuMD2600 to its repository, and let `mdfw` write the two files that it needs,
`mdfw.ini` and `emu/mdfw_app.c`:

```sh
git submodule add https://github.com/sidecartridge/emuMD2600.git emu/emumd2600
emu/emumd2600/tools/mdfw init
```

List your sources in `mdfw.ini`, `main.c` included, without those that drive the
hardware itself. Then:

```sh
emu/emumd2600/tools/mdfw build
emu/emumd2600/tools/mdfw run --tv pal
```

[The guide](docs/GUIDE.md#building-your-firmware) says what to leave out, and what is
different on a computer.

## Your firmware as a test

```sh
mdfw run --headless --tv pal --frames 300 --script play.txt \
    --screenshot last.png --record film.avi --report last.json build/app.mdfw
```

`play.txt` says what is pressed at each frame. `last.json` has how the run ended, the
lines of each frame, the console's RAM and the variables you chose. A run with no
window gives the same result every time, unless it uses the network. The exit status
says if the firmware failed, drove the bus against the 6507 or jumped to Booster
([all of them](docs/GUIDE.md#running-a-rom)).

## With a coding agent

`mdfw skill install` adds [the skill](skills/emumd2600/SKILL.md) to your repository for
Claude Code. It is plain Markdown: point any other agent to the file.

## Read more

| In the guide | |
| --- | --- |
| [Running a ROM](docs/GUIDE.md#running-a-rom) | options, exit statuses, films, [scripts](docs/GUIDE.md#a-script-of-what-is-pressed) |
| [What the 6507 did](docs/GUIDE.md#what-the-6507-did) | the trace, for a ROM or for your firmware |
| [The board](docs/GUIDE.md#the-board) | pins, buttons, flash, reboots, [the microSD card](docs/GUIDE.md#the-microsd-card) |
| [Time](docs/GUIDE.md#time) | how the 6507 and the two cores take turns |
| [Wi-Fi](docs/GUIDE.md#wi-fi) and [Bluetooth](docs/GUIDE.md#bluetooth-controllers) | how to turn them on, and make them fail |
| [Bank switching](docs/GUIDE.md#bank-switching) and [the command channel](docs/GUIDE.md#the-command-channel) | what a firmware needs to have |
| [Checking](docs/GUIDE.md#checking) | the tests of emuMD2600 itself |

## Credits

### Neil Rackett, author of EmuMD

emuMD2600 exists because of [EmuMD](https://github.com/neilrackett/emumd), which runs
the Atari ST Multi-device's firmware in Hatari. From it come:

- **the idea**: compile the firmware's own C for the computer, and plug it into an
  emulator as the cartridge;
- **the design**: the `.mdfw`, its interface with the emulator, `mdfw.ini` and the
  `mdfw` command;
- **much of the code**: the stand-ins for the Pico SDK, the flash, the microSD card,
  Wi-Fi and Bluetooth, and the first version of nearly everything else.

About half of the source files here still carry Neil's copyright notice. What we added
is the Atari 2600's side: the bus of the 6507, the turns that the cores take with it,
bank switching, the command channel and the changes to Stella.

**If you have an Atari ST, use [EmuMD](https://github.com/neilrackett/emumd).** If
emuMD2600 is useful to you, give EmuMD a star too. Faults here are ours: report them
here, not to Neil.

### The Stella Team

[Stella](https://stella-emu.github.io) is by Bradford W. Mott, Stephen Anthony and the
Stella Team. Everything you see and hear of the console is their work.

### Also used

[lwIP](https://savannah.nongnu.org/projects/lwip/) and
[libslirp](https://gitlab.freedesktop.org/slirp/libslirp) for Wi-Fi. The Bluetooth
stand-in follows the interface of
[Bluepad32](https://github.com/ricardoquesada/bluepad32), by Ricardo Quesada.

## Licence

GPL-3.0-or-later ([LICENSE](LICENSE)), as EmuMD is, but for `stella/build-stella.sh` and
`include/emumd2600_plugin.h`, which are GPL-2.0-or-later as Stella is
([stella/COPYING](stella/COPYING)). A `.mdfw` has the runtime in it: if you give one to
somebody, the GPL applies to the whole.
