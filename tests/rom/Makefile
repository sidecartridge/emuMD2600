# Assembles the test ROMs with DASM. The built ROMs are committed, so this is
# needed only after changing one: make DASM="vcs2600 dasm" uses the Atari 2600
# toolkit's container, at this version.
DASM ?= dasm
export VCS2600_IMAGE_TAG := 1.0.0

all: bars-pal.bin bars-ntsc.bin bus.bin inputs.bin film-pal.bin film-ntsc.bin trace.bin

bars-pal.bin: bars.asm
	$(DASM) $< -f3 -DNTSC=0 -o$@
bars-ntsc.bin: bars.asm
	$(DASM) $< -f3 -DNTSC=1 -o$@
bus.bin: bus.asm
	$(DASM) $< -f3 -o$@
inputs.bin: inputs.asm
	$(DASM) $< -f3 -o$@
trace.bin: trace.asm
	$(DASM) $< -f3 -o$@
film-pal.bin: film.asm
	$(DASM) $< -f3 -DLINES=312 -o$@
film-ntsc.bin: film.asm
	$(DASM) $< -f3 -DLINES=262 -o$@
