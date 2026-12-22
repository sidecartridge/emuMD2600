# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
# Assembles the 2600 program with DASM. hello_rom.h is committed, so this is
# needed only after changing it: make DASM="vcs2600 dasm" uses the Atari 2600
# toolkit's container, at this version.
DASM ?= dasm
export VCS2600_IMAGE_TAG := 1.0.0

hello_rom.h: hello.asm header.py
	$(DASM) hello.asm -f3 -DNTSC=0 -opal.bin
	$(DASM) hello.asm -f3 -DNTSC=1 -ontsc.bin
	python3 header.py rom_pal=pal.bin rom_ntsc=ntsc.bin > $@
	rm -f pal.bin ntsc.bin
