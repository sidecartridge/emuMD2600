# wifi: the Wi-Fi example.
# Copyright (C) 2026 Neil Rackett
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
#
#   make        build build/wi-fi.mdfw (needs libslirp)
#   make run    run it in Stella, PAL (TV=ntsc for NTSC; URL=http://... for
#               another page)

MDFW := ../../tools/mdfw
TV := pal
URL ?=

.PHONY: all run clean
all:
	$(MDFW) build

run: all
	$(MDFW) run --tv $(TV) $(if $(URL),-O 'url=$(URL)') build/wi-fi.mdfw

clean:
	rm -rf build
