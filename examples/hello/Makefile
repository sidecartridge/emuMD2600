# hello: the example firmware.
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
#
#   make        build build/hello.mdfw
#   make run    run it in Stella, PAL (make run TV=ntsc for NTSC)

MDFW := ../../tools/mdfw
TV := pal

.PHONY: all run clean
all:
	$(MDFW) build

run: all
	$(MDFW) run --tv $(TV) build/hello.mdfw

clean:
	rm -rf build
