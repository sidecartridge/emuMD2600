# Assembles the test ROMs with DASM. The built ROMs are committed, so this is
# needed only after changing one: make DASM="vcs2600 dasm" uses the Atari 2600
# toolkit's container.
DASM ?= dasm

all: bars-pal.bin bars-ntsc.bin bus.bin inputs.bin

bars-pal.bin: bars.asm
	$(DASM) $< -f3 -DNTSC=0 -o$@
bars-ntsc.bin: bars.asm
	$(DASM) $< -f3 -DNTSC=1 -o$@
bus.bin: bus.asm
	$(DASM) $< -f3 -o$@
inputs.bin: inputs.asm
	$(DASM) $< -f3 -o$@
