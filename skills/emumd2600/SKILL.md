---
name: emumd2600
description: Build and run Atari 2600 Multi-device (RP2350) firmware on this computer, in Stella, with emuMD2600. Use when making a firmware build as a .mdfw, writing or fixing its mdfw.ini or emu/mdfw_app.c, fixing mdfw build or link errors, or running a firmware with no window to check what the console shows and what the firmware did.
---

# emuMD2600

`mdfw` compiles a firmware's own C for this computer as a `.mdfw`, which Stella
runs as the cartridge. The runtime stands in for the Pico SDK and the board. It is
not RP2350 emulation: the `.uf2` is not used, and the firmware takes no time, or what
`mdfw.ini`'s `[time]` declares (the guide's Time).
**Never conclude anything about speed or timing from a run.**

## Find the tool

In order: `emu/emumd2600/tools/mdfw` (the usual submodule), `mdfw` on `PATH`, or
`../../tools/mdfw` from this skill's folder (resolve links with `pwd -P`). In that
repository, `docs/GUIDE.md` is the reference and `examples/hello` the smallest
whole firmware. The guide's "Building your firmware" says how to add it to a
project.

`mdfw stella` builds the emulator, once for each user, in some minutes. If `mdfw`
warns that Stella is from another version, run it again.

## Make a firmware build

1. `mdfw init` writes `mdfw.ini`, with its keys explained, and the glue.
2. List the sources, `main.c` included. Leave out `romemul.c`, `hw_config.c`, the SD
   driver, lwIP, the CYW43 driver, Bluepad32 and BTstack.
3. `mdfw build`, and fix what it says:

| Error | Fix |
| --- | --- |
| a header of the SDK is not found | leave out the source that needs it, or put a small stand-in in a folder of `[compile] shims` |
| undefined symbols at the link | a source that was left out has it: add it if it is logic, else define a stand-in in the glue |
| `cast to smaller integer type`, or a wrong flash address | pointers have 64 bits here: use `uintptr_t` |
| `function definition is not allowed here` | a nested function, GCC's alone: move it out |
| `<inline asm>` errors | guard ARM code with `defined(__arm__)` |
| `cyw43_arch.h` or `lwip/` is not found | add `[wifi]` |
| `uni.h` is not found | add `[bluetooth]`, and `[wifi]` |
| `sdcard.h`'s functions are missing | list the runtime's `template/sdcard.c` in place of the firmware's own |

## Run it and look

Always with no window and a limit, unless the user asks to see it:

```sh
mdfw run --headless --tv pal --frames 300 --timeout 120 \
    --screenshot last.png --report last.json --log run.log
```

- Look at `last.png`, and read `last.json`: the exit status and why, the lines of
  each frame, the console's RAM from `$80`, and the variables of the firmware that
  `[variables]` lists. Add the ones you need there instead of printing them.
- `printf` goes to the log; `DPRINTF` too, with `-V`.
- Exit status 0 is only that every frame ran. 10 is a jump to Booster without `--booster`, 11 a drive
  against the 6507's write, 12 a firmware that failed. The guide has them all.
- Without `--sd DIR` there is no microSD card.
- To test the way to Booster and back: `--booster FILE.mdfw`, with emuMD2600's
  `examples/booster` as a stand-in, and `-O launch=500`. The guide's "Booster and an
  app" says what to look at in the report.
- Buttons: `-O select=1000,2000`, `up=`, `down=`, in milliseconds. A key that is
  misspelt gets a warning; a time after the last frame does nothing. For the
  joysticks and the console's switches, `--script FILE`, which also saves the picture
  and the report of any frame.
- A build that must fail a test: `mdfw build --replace OLD.c=NEW.c -o FILE`.
- `-O flash.cut=N` cuts the power at a flash write: the guide's "The power cut".
- `--record film.avi` films it.
- `--trace run.trace` writes each access of the 6507, and `--trace-at 1FF8-1FFF` only
  those: for a ROM that goes wrong, or to see what it asks of the cartridge.
- The same command gives the same run, unless it uses the network. Compare
  `mdfw.served` of two reports to know that the 6507 saw the same.
- The firmware's computer is `10.0.2.2`; `-O wifi_forward=tcp:8080:80` lets this one
  in; `-O wifi=badauth` makes joining fail.

If the run ends saying that a core is in a loop that waits for nothing, that loop
spins on a plain variable: put `tight_loop_contents()` in it, as the SDK advises.
