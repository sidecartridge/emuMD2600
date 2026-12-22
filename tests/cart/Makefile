# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
# Assembles the 2600 program with DASM. cart_rom.h is committed, so this is
# needed only after changing it: make DASM="vcs2600 dasm" uses the Atari 2600
# toolkit's container, at this version.
DASM ?= dasm
export VCS2600_IMAGE_TAG := 1.0.0

cart_rom.h: cart.asm ../../examples/hello/rom/header.py
	$(DASM) cart.asm -f3 -DNTSC=0 -opal.bin
	$(DASM) cart.asm -f3 -DNTSC=1 -ontsc.bin
	python3 ../../examples/hello/rom/header.py rom_pal=pal.bin rom_ntsc=ntsc.bin > $@
	rm -f pal.bin ntsc.bin
