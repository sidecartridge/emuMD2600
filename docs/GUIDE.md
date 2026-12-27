# emuMD2600 developer guide

emuMD2600 runs a ROM in its own build of [Stella](https://stella-emu.github.io),
with a window or without one, the same way every time, and an Atari 2600
Multi-device firmware as the cartridge beside it. The [README](../README.md) says
what that proves and what it does not.

## Building Stella

[The README](../README.md#1-install-what-it-needs) says what to install on each system.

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

`--tv` is required, here or as `tv = pal` in `[run]` of the `mdfw.ini` in the
current folder: Stella guesses the standard by running the ROM first and
then resetting it, which a board on the bus would notice. A PAL ROM with
`--tv ntsc` shows a rolling picture, and Stella cuts its frames short: the
report's `lines` go 310, 53, 261 and again, 624 for two frames of 312. So compare
such a run with the ROM's own in the same standard, not with 312.

`--headless` opens no window and no sound device, does not follow real time,
ignores your Stella settings and uses a fixed random seed, so the same run
gives the same picture. It runs `--frames N` frames (500), and `--screenshot FILE`
saves the last one. `--log FILE` keeps what Stella says, and `--timeout N`
stops it after N seconds. With no file named, `mdfw run` builds what `mdfw.ini`
says and runs that. Anything after `--` goes to Stella as it is:
`-- -resetat 20`, for one, switches the console off and on after frame 20.

| Exit status | |
| --- | --- |
| 0 | every frame was run |
| 1, 2 | `mdfw` or Stella could not start: read the message |
| 3 | the ROM is missing or is not one, or the script or `--trace-at` cannot be read |
| 4 | the picture, the report, the recording or the trace could not be saved, or [a frame to save](#a-script-of-what-is-pressed) never came |
| 5 | told to quit before the last frame |
| 6 | the emulation stopped by itself |
| 10 | a `.mdfw`'s board jumped to Booster, and there was none (`--booster`) |
| 11 | it drove the bus while the 6507 was writing |
| 12 | its firmware failed |
| 13 | [the power was cut](#the-power-cut), as asked |
| 16 to 99 | its firmware ended the run with this code |
| 124 | `--timeout` |
| 128 + N | stopped by signal N: a crash |

A ROM that shows a red screen still exits with 0: what counts as a pass is for
the caller to decide.

`--report FILE`, with `--headless`, saves what happened as JSON: the exit
status and why the run ended, the scanlines of each frame (the first one is
short: the ROM had not started its picture), the console's 128 bytes of RAM
from `$80`, and what the board said if it ended the run. `end` is where the beam
was: the scanline, counted from the end of VSYNC as `lines` is, and the colour
clock, 0 to 227. `cartridge` is the type that Stella played (`F8`, `4K`, or `MDFW`)
and whether it detected it itself. To say the type, use `-- -bs F8`; a file's
extension, as in `game.f8`, does too, and wins.

A `--screenshot` is the last whole frame as the TIA drew it, with nothing of the
frame before: 320 pixels a line, two for each of the TIA's, and 274 lines for PAL
or 228 for NTSC. The first is scanline 32 or 23, counted as above. The colours are
those of Stella's `standard` palette, and no version changes them without saying so.

`--record FILE.avi`, with a window or without one, films the run in an AVI:
each frame as a PNG that loses nothing, and the TIA's sound, centred on zero as
Stella plays it. With a window, a frame that Stella had no time to draw is a copy
of the next. A film ends at 2 GB, or when a reload changes the size of the
picture. `ffmpeg` and the players made with it read it; to share one:
`ffmpeg -i FILE.avi -pix_fmt yuv420p film.mp4`. Each frame lasts the same: a
program whose frames differ in length plays with their average. A film whose run
crashed or had a `--timeout` is unfinished.

### A script of what is pressed

`--script FILE`, with `--headless`, holds the joysticks, the switches and the
board's buttons, frame by frame:

```
# frame  what
60  p0 up fire
90  p0                   # nothing held any more
90  console select
95  console
100 tv bw
120 set s_presses 7
```

| Line | |
| --- | --- |
| `FRAME p0 [up\|down] [left\|right] [fire]` | what player 0 holds from that frame on; `p1` for player 1 |
| `FRAME console [reset] [select]` | the console's two buttons |
| `FRAME tv color\|bw` | its TV switch |
| `FRAME difficulty0 a\|b` | player 0's difficulty switch; `difficulty1` for player 1's |
| `FRAME board [select] [up] [down]` | the Multi-device's own buttons, beside the options `select=`, `up=` and `down=` |
| `FRAME set NAME VALUE` | writes a variable of `mdfw.ini`'s `[variables]`, by the name the report gives it: a whole number, `31` or `0x1F`. Written once: the firmware may change it after. A `const` one crashes the run |
| `FRAME screenshot FILE` | saves the picture of that frame |
| `FRAME report FILE` | saves the report up to the end of that frame |

- **Frames** count from 0, as in the report's `lines`, and the lines go in their
  order. A frame begins when the ROM ends its VSYNC. A change is there from the
  start of its frame, and what is held stays until another line for the same thing.
- **What a frame saves** is what a run that ends there would (`--frames 60` for frame
  59), once the frame is drawn, whatever its place among that frame's lines. Two frames
  in a row show the whole of a screen that draws half of itself in each. If the run ends
  before the frame, there is no file, not even one from before, and a message says so.
  With `-resetat` at that frame, it is saved before the console goes off.
- **At power-on** the board starts before frame 0, so `0 board select` is a press
  after it. To hold a button from power-on, use `-O select=0+1000`.
- **Until its first line** everything is as Stella starts it: nothing held, colour,
  and both difficulties at B, unless Stella knows the ROM and starts it otherwise.
- **`p0` and `p1`** are joysticks: they do nothing in a ROM that Stella gives
  another controller, such as paddles.
- **A line that cannot be read** stops the run before its first frame, with its
  number. A `.mdfw`'s firmware has started by then.

## What the 6507 did

`--trace FILE`, with `--headless`, writes a line for each access of the 6507 to
its bus, in order, for a ROM and for a `.mdfw`:

```sh
tools/mdfw run --tv pal --headless --frames 20 --trace run.trace tests/rom/trace.bin
```

```
# emumd2600 trace 1
# cycle frame line clock kind addr value pc bank
# reset
...
26 0 0 78 arg F011 00 F00F 0
27 0 0 81 dummy 0090 B6 F00F -
28 0 0 84 write 0090 10 F00F -
...
# end 39623
```

| Field | |
| --- | --- |
| `cycle` | the 6507's cycles from the last reset |
| `frame`, `line`, `clock` | where the beam was at the end of that cycle. Frames start at 0, as in a script. Lines are counted from the end of VSYNC, as in the report, so VSYNC's are the last ones of a frame |
| `kind` | `op`, an instruction's first byte; `arg`, its other bytes; `read`; `dummy`, a read that the 6507 makes and does not use; `write` |
| `addr`, `value` | in hexadecimal, the address with the 16 bits that the program has. For a write, the 6507's value, though the cartridge may change it on the bus. `--` for a read that ended the run before its answer |
| `pc` | the instruction that made the access; `-` for the two reads of the vector at a reset |
| `bank` | the cartridge's at that address, as Stella numbers them: after a read, so on a hotspot the one changed to, and before a write. `-` below `$1000`, and for a `.mdfw` |

- **`--trace-at 1FF8-1FFF,19`** leaves only those addresses and ranges, compared by A0
  to A12: `1FF8` is `$FFF8` too. The TIA's mirrors are other addresses: `0000-0FFF` has them all.
- **A line that starts with `#`** is not an access, and there may be others in time: skip
  the ones you do not know. `# reset` is the console switched on, or off and on with
  `-resetat`, where `cycle` starts again at 0 and `frame` goes on. A real 6507 spends
  some cycles more there, which Stella does not have. A board that restarts leaves no
  line, as the 6507 does not stop.
- **A plug-in's own `cycle`** (`include/emumd2600_plugin.h`) is one more: there the two reads
  of the reset vector have a cycle each, and here the same one. It does not start again
  at a reset, where it gets another.
- **`# end` counts the accesses**, however the run ended. A file without it was cut: a
  crash, `--timeout`, or a disk that filled up, which ends the run with status 4. A run
  that could not start has no file.
- **Everything is some 400 KB a frame**, and there is no limit.
- **Every cycle is a line**, but for those that WSYNC stops the 6507: the read at which
  it stops is one, in the cycle that answers it. **INC and the like** write twice, first what they read: both are `write`.
  An undocumented NOP that reads memory has a `read`.
- **A program that sends no VSYNC** has its frames cut by Stella, some 360 lines each, and
  late if it does not touch the TIA either: there, go by `cycle` and `clock`.

## Building your firmware

A `.mdfw` is the cartridge: your firmware's own C, compiled for this computer as
a library that Stella asks for its answer on every bus cycle of the 6507. The
runtime stands in for the Pico SDK and the board.

Add emuMD2600 to your repository, pinned, and start from its files:

```sh
git submodule add https://github.com/sidecartridge/emuMD2600.git emu/emumd2600
emu/emumd2600/tools/mdfw stella          # once for each user
emu/emumd2600/tools/mdfw init            # mdfw.ini, and emu/mdfw_app.c, the glue
emu/emumd2600/tools/mdfw skill install   # for coding agents, if you use them
```

| Command | |
| --- | --- |
| (`mdfw` is `emu/emumd2600/tools/mdfw`) | |
| `mdfw init [DIR]` | add `mdfw.ini` and the glue file |
| `mdfw build` | build the `.mdfw` that `mdfw.ini` describes, in `build/` |
| `mdfw build --replace OLD.c=NEW.c -o FILE` | the same with one source replaced: see below |
| `mdfw run [FILE]` | run a ROM or a `.mdfw`; with no file, build and run `mdfw.ini`'s |
| `mdfw info FILE.mdfw` | its name, version and interface |
| `mdfw stella` | build Stella; `--list` and `--prune` look after the cache |
| `mdfw skill install` | link the skill into `.claude/skills` (`--user`, `--copy`) |

1. List your sources in `mdfw.ini`, `main.c` included. Leave out what drives the
   hardware itself: the bus engine (`romemul.c`), `hw_config.c`, the SD driver,
   and the SDK's own libraries.
2. The glue calls your `main()`, and is enough as `init` writes it. A stand-in of
   your own for a function that is missing can go there too.
3. `mdfw build`. If a function is undefined, a source that you left out has it:
   add it, or define a stand-in.

A test needs a build that fails it. `--replace OLD.c=NEW.c` compiles `NEW.c` in the
place of a source, named as in `mdfw.ini`. `NEW.c` stays where it is, and is often a few
lines that change something and then include the original; the headers beside the
original are found, and its `[variables]` still work. It is a build apart, in a folder of
its own, and the usual one stays as it was. With no `-o`, it is in that folder too.

With no firmware yet, copy `firmware` and `rom` from `examples/hello`, and its
`[sources]` and `[compile]`. The 2600 program is `rom/hello.asm`. `rom/Makefile`
assembles it, with DASM or the Atari 2600 toolkit's container, into the header
that `main.c` includes.

`mdfw init` writes the keys of `mdfw.ini` with their explanation. It leaves out
three: `build_dir` in `[firmware]` (`build/mdfw`), `ldflags` in `[compile]`, and
`stella` in `[run]`, another Stella to run. A section or a key that is not one of
those gets a warning. With no `uuid`, a `uuid.txt` beside
`mdfw.ini` is read. Besides:

- **Headers** are looked for in your `shims`, then in the runtime's own (the Pico
  SDK, FatFs, `debug.h`), then in your `include` folders. A header that includes
  another in quotes finds the one beside it first.
- **`pico/runtime_init.h`** has the `PICO_RUNTIME_INIT_FUNC_*` macros. Those functions
  run before `main()`, in the order of their priorities, at each start of the board,
  and the `PER_CORE` ones on core 1 too. The SDK's own ones are not there. C++ constructors
  run before them here, and after them on the board.
- **`EMUMD=1`** is defined, and `PICO_ON_DEVICE=0`, for code that has to differ.
- **Pointers have 64 bits here.** `(uint32_t)&symbol - XIP_BASE` needs
  `uintptr_t`, and a pointer does not fit in the FIFO between the cores. Enums and
  `char` are as on the board.
- **clang has no nested functions**, which GCC allows: move them out. ARM assembly
  goes behind `defined(__arm__)`, as `__ARM_ARCH` is there on Apple Silicon too.
- **The bus engine** that is modelled is the one with `romemul_start()` and
  `romemul_watchStart()`, as in `examples/hello/firmware/romemul.h`, for 4 KB, or
  banks of 4 KB (see [Bank switching](#bank-switching)).

## Running a .mdfw

`examples/hello` is a whole one: a firmware with its `main()`, and the 2600
program it serves.

```sh
tools/mdfw build -f examples/hello/mdfw.ini
tools/mdfw run --tv pal --headless --frames 300 -O select=1000,2000 -O up=3000 \
    --screenshot last.png --report last.json examples/hello/build/hello.mdfw
```

UP reboots the example, so its `s_presses` counts from 0 again.

| Option | |
| --- | --- |
| `-O KEY=VALUE` | an option of the `.mdfw`'s own; repeat it for more |
| `--sd DIR` | the folder that is its microSD card; without it there is no card |
| `--booster FILE.mdfw` | Booster's image, which starts when the app goes to it: see [Booster and an app](#booster-and-an-app) |
| `-V` | show its debug output |

These options are the runtime's:

| `-O` | |
| --- | --- |
| `flash=FILE` | what the flash holds at power-on; `flash_save=1` also saves it there |
| `flash.cut=N` | [cut the power](#the-power-cut) at flash write N |
| `settings=0` | do not make Booster's settings |
| `select=MS[+HOLD],...` | press SELECT at MS milliseconds from power-on, for HOLD (200); the same for `up=` and `down=`. `select=0+1000` holds it from power-on |
| `contention=count` | count the writes to an address the board drives (`mdfw.contentions`), instead of ending the run at the first |
| `time=0`, `time=1` | the board's work takes no time, or its declared time, whatever `mdfw.ini` says: see [Time](#time) |
| `time.work=US`, `time.page=US`, `time.boot=US` | another duration than `mdfw.ini`'s, in the same units |
| `time.slow=N` | the works, the page works and the flash take N times as long |
| `channel.late=US` | the board hears each byte of the [command channel](#the-command-channel) that much later; `never`: not at all. With or without `[time]` |
| `every_cycle=1` | wake a core that waits at every cycle, for a test: slow. The 6507 sees the same if the firmware's loops use the bus, a watcher, a FIFO, a lock, the command channel or `time_reached()` |

An option that nothing reads, as a misspelt one, gets a warning when the run ends.

Stella's saved states, time machine and format changes are off with a `.mdfw`:
its program cannot go back, and it was told the format at power-on. Reloading
the ROM (Ctrl+R) switches the board off and on. With a window,
a board that ends the run leaves you in Stella's debugger, with the reason.

### Time

The firmware's cores and the 6507 take turns, so a run repeats exactly. A core
runs until it waits: in a sleep, a FIFO, a lock, or a loop that finds nothing
new in the bus, the clock or a watcher. **It takes no emulated time** by itself, so
a run says whether the firmware does the right thing, and not whether it does it in
time. `runtime/turns.h` has the rules.

With a `[time]` section in `mdfw.ini`, which `mdfw init` writes, the board's work
takes the time that you declare, in microseconds:

```ini
[time]
work = 330   ; what a core does at once, if it writes in the served ROM
page = 80    ; core 1's page work
boot = 8000  ; from a reboot to main()
```

**Take them from your board**: the longest that your firmware's own counters have
recorded there. They are declared, never measured here, and those above are only a
start.

- **A work** is all that a core does between two waits, if it changes a byte that
  the 6507 is served. What else it does in that turn, as a drawing after a copy, is
  part of it; a turn that changes none of those bytes takes no time. What a
  timer's callback changes is a work of its own, beside core 0's.
- **The 6507 reads the old bytes until the work ends**, and then all the new ones.
  The core does nothing else meanwhile, and the other one goes on. A sleep, a
  flash write or a wait with a time limit that follows begins after it.
- **A page read half written ends the run** with status 12: the 6507 read two
  different bytes of one work before its end. One byte alone may be read, as it is
  old or new: a token that the program waits for. So if the work ends when only one
  byte of the page has been read, just the picture shows it.
- **A page work** takes its time whether it writes or not. The hotspots read
  meanwhile are served late (`vcsromPageWork.late`), and a byte of the command
  channel is lost.
- **The boot** is what comes before `main()`. A sleep or a flash write in `main()`
  before it serves is added to it. With Booster too, it is the app's.
- **A cold console** reads its first byte 14.7 ms after the `main()` of a board that
  takes 8 ms to boot. One that does not serve by then ends the run with status 12.
- **The flash** takes what was measured on the board: 56.2 ms to erase a sector,
  238 ms a block of 64 KB, and 0.5 ms to write 256 bytes. The core that asks waits.
- **What it does not say.** A pass means that the 6507's side is right if the
  board keeps to those times. The bytes of a work do not come one by one, a switch
  of bank is always in time, and what the cores tell each other, a file, the radio,
  DPC+'s display data and the bytes for the [bus stuffing](#bus-stuffing) take no
  time. A clock read at the start and at the end of a work gives 0. If two things
  come during a work, `every_cycle=1` may take them in the other order, unless
  they and what began the work come through a watcher or the FIFO between the cores,
  each looked at once in a round of the loop.
- `mdfw.declared_time` in the report is 1 if the app's time was on, 2 if Booster's
  was, 3 if both.

To look for what is too slow, run with `time.slow=1.5`, `2` and more. To see what your
program does when the board is late or silent, use `channel.late`.

The rest is the same with time and without it:

- A loop that finds nothing looks again up to 64 cycles later. The bus, a
  watcher, a FIFO, a lock, a byte of the command channel or the time
  `time_reached()` asks about wakes it at once; a plain variable that the other core changes, or the clock read as a
  number, does not. Look at each once in a round: a loop that asks one twice may
  wait before it gets to what came to another.
- A loop on a plain variable needs `tight_loop_contents()` in it; without it the
  run ends after 10 seconds.
- The bus engine is a model of `romemul.h`'s functions (`runtime/engine.c`).
  A loop that reads the pins through `sio_hw` is not run: its core stops there,
  and the log says so. Core 1's loop that hears the command channel is modelled
  (see below), and so is the wait for a hand-over: a firmware's own
  `handover_waitTrigger()` gives way to `runtime/handover.c`, if the folder of its
  `handover.h` is in `mdfw.ini`'s `include` and `HANDOVER_TRIGGER_ADDR` is a plain
  number there. One cycle at that address ends it: how long the address holds is
  not modelled.

### The board

| Part | Here |
| --- | --- |
| Flash | 16 MB at `XIP_BASE`, blank unless `flash=` says otherwise. The chip's address `0x10000000` is not there on a computer: read through `XIP_BASE` |
| Booster's settings | made if the flash has none: `BOOT_FEATURE` is `mdfw.ini`'s `uuid`, `TV_STANDARD` is `--tv`'s |
| A jump to Booster | the run ends with status 10, or Booster starts if there is one (`--booster`). In a build for a computer the app calls `poweronHostJump(stackTop, resetHandler)`, which the runtime has |
| Pins | all 48, low unless driven, pulled up or pressed. The port's have what is on the bus |
| Buttons | SELECT (GPIO 1), UP (22) and DOWN (31), high while pressed, by reads and by the interrupts of their edges |
| LEDs | each change of EMUL (GPIO 4) and VOL (5) is in the log with its time; the report has `mdfw.emul_led` and `mdfw.emul_led_changes`, and the same for `vol` |
| `printf` | goes to the log |

**A power-on** gives the firmware fresh variables, zeros in the watchdog's
scratch registers and noise in `__uninitialized_ram`. The board runs alone until
it serves, for up to 2 seconds, and then the 6507 starts.

**`watchdog_reboot()`** keeps `__uninitialized_ram` and the scratch registers
(but 4, which the SDK clears), and the 6507 runs on. The board drives nothing for 8 ms, the model's one value: a
start on the board may take less, or more. A program that is still reading the
cartridge runs wild, as it would there, and the report's `mdfw.dark_reads`, the
6507's reads of a cartridge that served nothing, is not 0. The example leaves the cartridge first, and
`examples/hello/mdfw-fails.ini` builds one that comes back too soon.

### The power cut

```sh
tools/mdfw run ... -O flash=f.bin -O flash_save=1 -O flash.cut=12 app.mdfw   # status 13
tools/mdfw run ... -O flash=f.bin -O settings=0 app.mdfw                     # the power is back
```

- **N counts** each sector erased and each page programmed since power-on, also inside one
  call, through reboots and by both images. The one that it names **is not done**, nor what
  comes after, and the run ends with status 13. The report's `board` says which it was
  and its address. A run with no cut has the total in `mdfw.flash_writes`.
- **The next run** is the power-on: it has the flash and the card as they were left, and
  no more. A file of the card is as long as at its last `f_sync()` or `f_close()`:
  so it is after a reboot and a jump between Booster and the app, too. Without `settings=0`, a settings sector left blank gets Booster's settings made. With
  Booster, `mdfw.in_booster` says which image runs.
- **A copy of an app** is not what the next run starts, as the app is the `.mdfw` that you
  give. So look at `mdfw.slot` in the run that was cut: 0, nothing wrote the slot's first
  sector; 1, there is an image's mark in it; 2, there is none, and the real board would
  wait in BOOTSEL. An image with its mark may be incomplete all the same.
- **It is a model:** a write is done or it is not. What a chip has after an erase that was
  interrupted is not known from here.

### Booster and an app

```sh
make -C examples/booster          # a stand-in for Booster, and the example app
tools/mdfw run --tv pal --headless --frames 300 -O down=1000 -O launch=500 \
    --booster examples/booster/build/booster.mdfw examples/hello/build/hello.mdfw
```

Each is a `.mdfw` of its own, built with the same emuMD2600. As in the board's
flash, the app is in the slot: **every start of the board starts the app**, and its
own check at power-on decides whether to jump to Booster. Booster's reboot starts the
app again.

- **What goes from one to the other** is the flash, the scratch registers, a watchdog
  that counts, the buttons, the random numbers and the microSD card. Never RAM: `__uninitialized_ram` is noise after the other one ran.
- **The app is the `.mdfw` that you gave.** What Booster copies to the slot is not
  run. If it leaves another app's uuid in `BOOT_FEATURE`, the run ends with status 12
  and says which.
- **The flash** gets a Booster that an app can find at `0x800000`, a stack and an
  entry, if it has none there (`flash_save=1` leaves them out). The settings that are made choose the app, so to
  begin in Booster hold SELECT: `-O select=0+100`.
- **The report** has Booster's `[variables]` as `booster.NAME`, for `set` in a script
  too; `mdfw.in_booster`, 1 while it runs; and `mdfw.changes`, how many times one
  followed the other since power-on. An image's variables stay as it left them while
  the other one runs.

[`examples/booster`](../examples/booster) is the stand-in, for the tests of your
app: one screen, and no card, network or list. UP launches the app. Its options:

| `-O` | |
| --- | --- |
| `launch=MS` | launch it that long after each start of the stand-in |
| `app=UUID` | launch another app: the run has to end with 12 |
| `wait=N` | how long the 6507 stays away at a launch; 4 is too short for the board |

### The microSD card

It is FatFs (`ff.h`) on the folder of `--sd`, or of `sd` in `mdfw.ini`'s `[run]`:
names ignore case, and what the firmware writes is there afterwards. Without a
folder the first use of the card, or a mount at once, gives `FR_NOT_READY`. There
is no driver below FatFs: leave `hw_config.c` out of `[sources]`, and if the
firmware has the template's `sdcard.h`, list `runtime/template/sdcard.c` in place
of its `sdcard.c`.
`hardware/spi.h`, `sd_card.h` and `sd_timeouts.h` have the names that other code
uses, `sd_get_by_num()` finds no card driver, and a card's speed is not modelled.

### Wi-Fi

With `[wifi]` in `mdfw.ini`, the firmware's own network code (`cyw43_arch`, lwIP
and what it builds on them) runs as it is, through this computer's connection:
libslirp, [which the README installs](../README.md#1-install-what-it-needs), makes the
device's connections as an ordinary program, with no permissions to give.

```ini
[compile]
include = rp/src              ; where lwipopts.h is

[wifi]
lwip = pico-sdk/lib/lwip      ; default: 2.2.1, the SDK's, downloaded once
apps = http/http_client.c     ; the lwIP apps you use, from its src/apps
arch = poll                   ; or background, as pico_cyw43_arch_lwip_* has it
```

Leave lwIP and the CYW43 driver out of `[sources]`. Joining any network works,
whatever its password. The device is then `10.0.2.15`; `10.0.2.2` is this
computer, so its `localhost:8000` is `http://10.0.2.2:8000/` there.

| `-O` | |
| --- | --- |
| `wifi=badauth` | joining fails as with a wrong password; also `nonet`, `fail`, and `off`, where a scan finds nothing |
| `wifi_join_ms=N` | how long joining takes (250) |
| `wifi_rssi=N` | the signal, in dBm (-45) |
| `wifi_forward=tcp:8080:80` | `localhost:8080` reaches the device's port 80; several with commas, `udp:` too |
| `wifi_pcap=FILE` | save every frame, for Wireshark |
| `board_id=E6614103E74D4401` | the board's ID; the MAC address ends with its last 3 bytes |

- The answers come in the computer's time, so a run that uses the network does not
  repeat exactly. While frames are moving, a headless run is held to real time.
- An access point starts, and nothing can join it. The radio is not emulated.
- lwIP's HTTP client leaves `altcp_recved()` to your `recv_fn`: without it, a page
  larger than `TCP_WND` stops half way, as on the board.

`examples/wifi` fetches a page and shows its HTTP status on the TV:

```sh
tools/mdfw build -f examples/wifi/mdfw.ini
tools/mdfw run --tv pal --headless --frames 300 --screenshot last.png \
    -O url=http://10.0.2.2:8000/ examples/wifi/build/wi-fi.mdfw
```

### Bluetooth controllers

A firmware that takes controllers with
[Bluepad32](https://github.com/ricardoquesada/bluepad32), as a custom platform,
runs with pads that a file plays, in place of the radio.
Add `[bluetooth]` to `mdfw.ini`, next to `[wifi]` (the Bluetooth
controller is the Wi-Fi chip's, brought up by `cyw43_arch_init()`, so
`[bluetooth]` without `[wifi]` is refused), and keep the firmware's
platform (its `struct uni_platform` and the code that calls `uni_init()`)
in `[sources]`; leave Bluepad32 and BTstack out, as with lwIP.

```ini
[wifi]
arch = poll

[bluetooth]                   ; nothing to set
```

The runtime stands in for `uni.h`: `struct uni_platform` (every member, so a
designated initialiser builds as it is), `uni_hid_device_t` with its
`name`, `controller` and `report_parser`, `uni_gamepad_t` and the
`DPAD_*`, `BUTTON_*` and `MISC_BUTTON_*` bits, the `uni_bt_*` calls (the
`_safe` ones wait for the next poll, as calls from another task do; the
`_unsafe` ones run at once), and `uni_hid_device_get_idx_for_instance()`
and `_get_instance_for_idx()`, where an index is a place in the device
table, as in Bluepad32. The firmware's own `sdkconfig.h` is read for
`CONFIG_BLUEPAD32_MAX_DEVICES` (4 without one). What a platform does not
use (the console, properties, the HID parsers) is not there, so code that
calls it fails to build rather than to link.

The pads come from a script, one line per event, named with
`-O pads=FILE`:

```
# ms   slot  what
0      0     connect Xbox Wireless Controller
500    0     state buttons=0x1 lx=-512        # A down, stick hard left
700    0     state buttons=0                  # A up; the stick stays
1000   1     connect                          # a second pad, unnamed
1000   1     norumble                         # with no motors
3000   0     disconnect
```

| Line | |
| --- | --- |
| `MS SLOT connect [NAME]` | A pad arrives in slot `SLOT` (0 to `CONFIG_BLUEPAD32_MAX_DEVICES` - 1): offered to `on_device_discovered` as a gamepad (a platform that declines is obeyed), then `on_device_connected`, `on_device_ready` (anything but `UNI_ERROR_SUCCESS` drops it again, as Bluepad32 does) and one `on_controller_data` at rest. The name is the rest of the line, and empty without one, as Bluepad32 hands some pads |
| `MS SLOT state KEY=VALUE...` | The pad's report changes and `on_controller_data` is called: `buttons` (`BUTTON_*` bits), `misc` (`MISC_BUTTON_*`), `dpad` (`DPAD_*`), `lx ly rx ry` (the sticks, -512 to 511, 0 at rest), `lt rt` (brake and throttle, 0 to 1023); hex (`0x3`) or decimal. A key not given keeps its value |
| `MS SLOT disconnect` | `on_device_disconnected`, and the slot is empty |
| `MS SLOT norumble` | The pad's `report_parser.play_dual_rumble` becomes NULL, as on a pad with no motors |

`MS` is emulated milliseconds from `uni_init()`, so `0` is as soon as
Bluetooth is up; lines are in time order, `#` starts a comment, and a
line that is wrong is reported with its number and left out. Events fire
inside `cyw43_arch_poll()`, where BTstack would fire the callbacks on the
Pico W, so the firmware has to poll the chip from its main loop, as a
`pico_cyw43_arch_lwip_poll` firmware does (`arch = background` is not
covered: nothing polls for it yet).

What the firmware asks of a pad goes to the log, as does the script's
progress, without `-V`, so a headless run can be checked with `grep` on
its `--log`:

```
md: Pads: Bluepad32: scanning
md: Pads: Bluepad32: pad 0 connected "Xbox Wireless Controller"
md: Pads: Bluepad32: pad 0 ready
md: Pads: Bluepad32: pad 0 leds=0x01
md: Pads: Bluepad32: pad 0 rumble weak=0 strong=200 for 100 ms
md: Pads: Bluepad32: bonds forgotten
md: Pads: Bluepad32: pad 0 disconnected
```

Things to know:

- **There is no radio.** No scanning for real pads, no pairing, no bonds
  (`uni_bt_del_keys_*` only logs), and no host joystick yet: a controller
  on your computer does not reach the firmware. `uni_bt_start_scanning_*`
  logs and sets what `uni_bt_is_scanning()` says; the script's pads
  connect whether or not the firmware is scanning.
- **Slots are the script's choice**, where Bluepad32 would give a pad the
  first free one, so a test can fill slot 2 on its own.
- **A power cycle** (or `watchdog_reboot()`) switches the
  chip off, pads and all, with no `on_device_disconnected`, and forgets
  the platform, as its RAM would be. When the firmware sets it again and
  calls `uni_init()`, the script is read again and plays from the start,
  as bonded pads would come back after a reboot.
- **`uni_bt_disconnect_device_safe(idx)`** drops the scripted pad in that
  slot at the next poll. A later `state` line for it is reported as not
  connected and left out; a later `connect` fills the slot again.

### Bank switching

A firmware whose `banks.h`, `romemul.h` and, below, `channel.h` declare what those
of [tests/banks](../tests/banks) do lists its `banks.c` in `mdfw.ini` as it is, and
gives the same definitions as its own build. `tests/cart` is a whole one.

```ini
[sources]
files =
    glue.c
    ../rp/src/banks.c

[compile]
defines = VCSROM_MASK=1

[variables]
report =
    glue.c: vcsromBanks.switches
    glue.c: vcsromBanks.current
    glue.c: vcsromBanks.strays
```

- **What runs.** The firmware's own scheme says which reads switch and to which
  bank, and its own banks in memory are served. Its `banks_start()` and
  `banks_setPageWork()` are replaced by the runtime's, because their loops only
  work on real pins. So a pass here says nothing about those loops or their
  timing.
- **Schemes.** Those of the table below. `banks_start()` returns false for one that
  the board would not start either, and the log says why.
- **The switch** is in time for the hotspot's own read: without the mask the 6507
  gets the new bank's byte there, as on the board.
- **The drive mask.** With `VCSROM_MASK` an entry has the byte in bits 0-7 and
  the pins that are driven in bits 8-15. The pins that are not keep what the bus
  had, and a write to such an address is no contention.
- **The page work** is called at each switch to bank 0. Hotspots read while it
  runs are served when it ends, up to four of each group of hotspots and the
  first group's first. `vcsromPageWork.late` counts the runs that ended with one
  waiting.
- **Alignment** is checked only to 4 KB, all that a computer guarantees. With the
  mask the board needs 8 KB, so a bank that `romemul_start()` accepts here may be
  refused there.

| Scheme | In its `BankScheme` | What the board does, and Stella may not |
| --- | --- | --- |
| F8, F6, F4, EF, DF, BF, JANE | `groups` of hotspots | |
| F0 | `counter` | |
| UA, 0840 | `lowMask`: hotspots with A12 low | Of a run of accesses outside the cartridge, only the first address is seen |
| F8SC, F6SC, F4SC, EFSC, DFSC, FA, CV | `ramSize`, `ramWrite`, `ramRead` | A read of the write port writes the byte that the bus has. Of two accesses to it in a row, at two addresses, only the second writes |
| E0 | `quarters`, `groups` | |
| 3F | `quarters`, `valueAddr` | Only `$003F` switches, and a read of it does too |
| FE | `valueAddr`, `valueNext`, `valueShift`, `valueXor` | |
| DPC+ | `dpc`, `regWrite`, `regWriteSize`; `banks_setDisplay()` before `banks_start()` | Only `DFxDATA`, `DFxLOW`, `DFxHI`, `DFxWRITE` and `DFxPUSH`. No ARM code, no fast fetch. Two writes in a row are as with RAM |

- **The page work and the command channel** go only with the first row: the other
  schemes' loops call neither.
- **With RAM, E0, 3F, FE and DPC+** the firmware needs `VCSROM_MASK`. It leaves
  undriven the addresses that the 6507 writes, and fills the RAM's read port in
  every bank before `banks_start()`.
- **With slices** (E0, 3F) the firmware gives a 4 KB frame for each slice, not a
  bank. Frame *n* has slice *n* in every quarter that switches, and the last slice
  in the others.
- **Their counters** can go in the report too: `vcsromSuperchip.writes` and
  `.rejects`, and `vcsromDpc.reads`, `.writes`, `.ignored` and `.rejects`.

### Code written ahead of the 6507

A firmware can write the page that the 6507 runs, a part at a time: it asks to be
told when the 6507 enters one part, and writes the next.

```c
int romemul_hotspotStart(uint32_t first);                    /* 4 addresses */
int romemul_hotspotGroupStart(uint32_t first, uint32_t bits); /* 2^bits */
```

Each returns the state machine of `pio2` that watches those addresses, or -1: `first`
is not a multiple of the group's size, `bits` is not 1 to 7, another size is in use,
or none is left. The
firmware reads them with `pio_sm_is_rx_fifo_empty(pio2, sm)` and
`pio_sm_get(pio2, sm)`, and any other state machine ends the run with an error.

- **One entry a stay**: the first address of the group that the 6507 reads or
  writes, and no other until it has been out of it. An instruction there that
  writes to the TIA goes out, so the next one is another entry.
- **The FIFO keeps four**, and later ones are lost.
- **There are four state machines**, all with groups of one size, and none is given
  back. A bank-switching scheme uses one for each of its `groups`, 3F none, and DPC+
  two more. UA and 0840 do not go with a watcher of your own.
- **The writing takes no emulated time** without a [`[time]`](#time) section, so a
  part that the board would write too late is in time here.

### Bus stuffing

The board can choose the byte that a register of the TIA gets: the 6507 writes `$FF`
through the TIA's mirror, `$40`-`$7F`, and the board pulls low the lines where its
own byte has a 0. The TIA gets the two bytes ANDed.

```c
bool romemul_stuffStart(void);  /* after romemul_start() */
void romemul_stuffStream(const uint8_t *bytes, uint32_t count);
void romemul_stuffWatch(bool enabled);
uint32_t romemul_stuffLeft(void);       /* bytes not read yet */
uint32_t romemul_stuffFifoLevel(void);  /* read, and not used */
```

The firmware needs `VCSROM_STUFF=1` in its `defines`, as on the board, and has no
drive mask: without the one or with the other, `romemul_stuffStart()` ends the run
with an error. It returns false beside a bank-switching scheme's watchers or your own.

- **A byte for each stuffed write**, in order, from the next one on. After the last
  one the TIA gets the 6507's own. A new stream starts at once, whatever was left.
- **The bytes are read while it plays**, four ahead, so they have to stay as they are.
- **The board cannot tell a read from a write**, nor see A8-A11: a read of
  `$40`-`$7F` uses a byte too, and so does a `pha` at `$0140`-`$017F`.
- **It looks at the first access outside the cartridge**, and not again until the
  6507 has read the cartridge. Until then it keeps the lines low, over the RAM's
  bytes too: code that stuffs runs from the cartridge.
- **`mdfw.stuffed_writes`** in the report counts the writes that got a byte. If it is
  less than the stream had, a read took one, or the 6507 wrote less.
- **What a pass does not say.** On the board the 6507 and the cartridge drive the
  same lines against each other, which some consoles may not stand. A run here says
  nothing about that, nor about whether the byte is there in time.

### The command channel

The 6507 sends the board a byte by reading an address of the command page, and
reads the answer in the ROM. The firmware's sources are listed as they are, with
or without `banks.c`:

```ini
[sources]
files =
    glue.c
    ../rp/src/channel.c

[compile]
defines = VCSROM_CHANNEL=1

[variables]
report =
    glue.c: channel_count
```

- **What runs.** The firmware's `channel_captureStay()`, its parser, its commands
  and its answers. Core 1's loop round the capture is the runtime's.
- **The folder of `channel.h`** goes in `mdfw.ini`'s `include`, even if the
  firmware finds it another way. So does that of `banks.h`.
- **Core 1's own loop** becomes the capture at its first read of the pins through
  `sio_hw`, and the log says so. Whatever else that loop does is not run.
- **A stay on the pages is one byte**, the first address of it, taken in its first
  cycle. Core 0 has its turn at once if it is going round its loop, not if it
  sleeps, so an answer can be there in the 6507's next cycle.
- **While core 1 is in a page work** it hears nothing. A stay that outlasts the
  work is taken when it ends.
- **F0's loop** does not hear the channel, and the log says so.
- **What a pass does not say.** The board's cores take time to hear a byte and its
  address lines settle; here neither happens. So no stay is
  too short, and what the firmware measures of its own loops says nothing of the
  board's.

**An input window** is the same thing on another page: the 6507 reads an address
that has its joysticks or its switches in the low byte. With
[a script](#a-script-of-what-is-pressed), a run can check that the firmware sees
what is pressed, as `tests/cart_test.py` does. A read whose index crosses a page
touches another page first, and the stay's one byte is that one's.

### The report

`--report FILE` saves the end of a run as JSON: its status, the lines of each
frame, the console's RAM, and the firmware's variables listed in `mdfw.ini`:

```ini
[variables]
report =
    src/main.c: frames
    src/main.c: state.lives
```

Each is a C expression and a source where it can be seen, `static` ones
included. `mdfw.served` is a hash of every cycle and its answer: two runs with
the same one were the same for the 6507.

## Checking

```sh
make check         # every check, on this computer
make check-linux   # the same from a clean clone in a Linux container (Docker)
```

The pictures in `tests/rom` are compared by pixels, because each system's zlib
packs a PNG its own way. After changing `tests/rom/bars.asm`,
`tests/run_test.py --store` stores them again, and `tests/hello_test.py` and
`tests/wifi_test.py --store` the examples': look at them before committing.

`mdfw run` finds the Stella that `mdfw stella` built, or the one of
`$EMUMD2600_STELLA` or `--stella`.
