# emuMD2600

Runs the firmware of the SidecarTridge **Atari 2600 Multi-device** on your
computer, in the Stella emulator: write an app, build it and see it on a TV
screen, with no board and no console.

<img src="examples/hello/hello-pal.png" width="320" alt="The example firmware's program: the word HELLO, twice, on a coloured background" />

Your firmware's own C is compiled for your computer, and answers each bus cycle
of the emulated 6507 as the cartridge would. The Pico SDK, both cores, the flash,
the microSD card, the buttons and LEDs, the Wi-Fi and Bluetooth controllers have
stand-ins. A run can have a window, or none: then it is the same every time, and
gives a picture, a film and a report, so it can be a test.

**What a pass does not prove.** This is not an RP2350 emulator, and your `.uf2` is
not used. The firmware takes no time here, so a run shows that it does the right
thing, never that it does it in time. The bus engine, PIO and DMA are a model:
the real ones need the real board.

## Start

It works on macOS and Linux. On Windows, use WSL2.

1. Install what it needs:

   ```sh
   xcode-select --install; brew install sdl2 libpng pkg-config               # macOS
   sudo apt install git make g++ pkg-config libsdl2-dev libpng-dev python3   # Linux, WSL2
   ```

2. Get it, and build its Stella. This is once, and takes some minutes:

   ```sh
   git clone https://github.com/sidecartridge/emuMD2600.git
   cd emuMD2600
   make stella
   ```

3. Run the example, in a window:

   ```sh
   make -C examples/hello run
   ```

   Or with none, and look at `build/last.png`:

   ```sh
   make
   tools/mdfw run --tv pal --headless --frames 300 --screenshot build/last.png \
       examples/hello/build/hello.mdfw
   ```

`examples/hello/firmware/main.c` is the whole firmware: change it, and run it
again. [The guide](docs/GUIDE.md) has the rest: your own firmware, what each part
of the board does here, scripts, films and reports.

## Credits

- **[EmuMD](https://github.com/neilrackett/emumd)**, by Neil Rackett, is the base of
  this project: it does the same for the Atari ST's Multi-device. Much of the runtime
  and of `mdfw` is its code.
- **[Stella](https://stella-emu.github.io)**, by Bradford W. Mott, Stephen Anthony and
  the Stella Team, is the emulator. Ours is
  [a fork of its release 7.0](https://github.com/sidecartridge/stella).

## Licence

GPL-3.0-or-later ([LICENSE](LICENSE)), but for `stella/build-stella.sh` and
`include/emumd2600_plugin.h`, which are GPL-2.0-or-later as Stella is
([stella/COPYING](stella/COPYING)). A `.mdfw` has the runtime in it: if you give
one to somebody, the GPL applies to the whole.
