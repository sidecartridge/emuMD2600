# Assembles bars.asm with DASM. The built ROMs are committed, so this is
# needed only after changing it: make DASM="vcs2600 dasm" uses the Atari 2600
# toolkit's container.
DASM ?= dasm

all: bars-pal.bin bars-ntsc.bin

bars-pal.bin: bars.asm
	$(DASM) $< -f3 -DNTSC=0 -o$@
bars-ntsc.bin: bars.asm
	$(DASM) $< -f3 -DNTSC=1 -o$@
