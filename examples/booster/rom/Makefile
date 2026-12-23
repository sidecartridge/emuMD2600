# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
# Assembles ../hello's 2600 program with this one's word. booster_rom.h is
# committed, as hello_rom.h is: see ../../hello/rom/Makefile.
DASM ?= dasm
export VCS2600_IMAGE_TAG := 1.0.0
HELLO := ../../hello/rom

booster_rom.h: $(HELLO)/hello.asm $(HELLO)/header.py
	cp $(HELLO)/hello.asm booster.asm
	$(DASM) booster.asm -f3 -DBOOSTER=1 -DNTSC=0 -opal.bin
	$(DASM) booster.asm -f3 -DBOOSTER=1 -DNTSC=1 -ontsc.bin
	python3 $(HELLO)/header.py rom_pal=pal.bin rom_ntsc=ntsc.bin > $@
	rm -f booster.asm pal.bin ntsc.bin
