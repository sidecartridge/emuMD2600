# booster: a stand-in for Booster, beside the example app.
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
#
#   make        build build/booster.mdfw, and ../hello
#   make run    run both in Stella, PAL (make run TV=ntsc for NTSC)

MDFW := ../../tools/mdfw
TV := pal

.PHONY: all run clean
all:
	$(MDFW) build
	$(MAKE) -C ../hello

run: all
	$(MDFW) run --tv $(TV) --booster build/booster.mdfw ../hello/build/hello.mdfw

clean:
	rm -rf build
