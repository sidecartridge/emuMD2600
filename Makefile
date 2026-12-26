# emuMD2600: Atari 2600 Multi-device emulation tools.
# Copyright (C) 2026 Neil Rackett
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
#
#   make check     everything: the runtime's tests and the runs in Stella
#                  (needs make stella first)
#   make check-linux  the same in a Linux container (Docker), Stella included
#   make stella    emuMD2600's Stella (~/.cache/emumd2600)
#   make           build the example firmware (examples/hello)
#   make test      the runtime's self-test, Bluetooth's and the reboot test
#   make test-run  mdfw run with no window: plain ROMs, a film, and the bus of
#                  a .mdfw
#   make test-parts  the flash, the card, core 1, Wi-Fi and Bluetooth, in Stella
#   make test-hello  the example: its pictures, buttons, restart, and the build
#                  that must fail
#   make test-booster  an app and a stand-in for Booster on one board
#   make test-template  md2600-template's own app starts and serves
#   make test-cart a cartridge with banks, a command channel and inputs
#   make test-local  what tests/local has: firmwares that are not public
#   make test-bluetooth  Bluetooth's alone (scripted controllers)
#   make test-reboot     fresh RAM at a reboot, in a .mdfw as loaded, and what
#                  two images share
#   make test-wifi the Wi-Fi example, against a web server here (needs libslirp)
#   make clean

MDFW := tools/mdfw
CC ?= cc
TEST_CFLAGS := -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter \
	-Iruntime/shim -Iinclude -Iruntime -Itests

.PHONY: all example check check-linux test test-run test-bluetooth test-reboot \
	test-wifi test-cart test-local test-hello test-parts test-booster test-template stella clean
all: example

check: test test-run test-hello test-booster test-cart test-parts test-wifi test-template test-local
	@echo "check: everything passes"

test-run:
	python3 tests/run_test.py
	python3 tests/plugin_test.py
	python3 tests/record_test.py
	python3 tests/trace_test.py

test-hello:
	python3 tests/hello_test.py
	python3 tests/script_test.py

test-booster:
	python3 tests/booster_test.py

# The radio's are skipped without libslirp.
test-parts:
	python3 tests/parts_test.py

# Skipped without the template's checkout.
test-template:
	python3 tests/md2600-template/template_test.py

test-cart:
	python3 tests/cart_test.py

# Nothing in a clone.
test-local:
	@for t in $(wildcard tests/local/*/*_test.py); do echo "python3 $$t"; python3 $$t || exit 1; done

# The sources are read from here and copied, so nothing is built in them.
# Stella is kept in a volume, so only the first time is long. STELLA_GIT may
# be a local clone.
check-linux:
	docker build -q -t emumd2600-linux tests/linux
	docker run --rm -v "$(CURDIR)":/src:ro -v emumd2600-cache:/cache \
		$(if $(wildcard $(STELLA_GIT)),-v "$(STELLA_GIT)":/stella.git:ro -e STELLA_GIT=/stella.git) \
		-e EMUMD2600_CACHE=/cache -e JOBS=2 emumd2600-linux sh -ec \
		'git clone -q /src /work && cd /work && make stella && make check'

example:
	$(MDFW) build -f examples/hello/mdfw.ini

build/turns_test: runtime/*.c runtime/*.h runtime/shim/*.h runtime/shim/*/*.h \
		include/*.h tests/console.h tests/turns_test.c
	@mkdir -p build
	$(CC) $(TEST_CFLAGS) -DVCSROM_STUFF=1 runtime/*.c tests/turns_test.c -lpthread -o $@

build/runtime_test: runtime/*.c runtime/*.h runtime/shim/*.h runtime/shim/*/*.h \
		include/*.h tests/console.h tests/runtime_test.c
	@mkdir -p build
	$(CC) $(TEST_CFLAGS) runtime/*.c tests/runtime_test.c -lpthread -o $@

build/main_test: runtime/*.c runtime/*.h runtime/shim/*.h runtime/shim/*/*.h \
		include/*.h tests/console.h tests/main_test.c
	@mkdir -p build
	$(CC) $(TEST_CFLAGS) runtime/*.c tests/main_test.c -lpthread -o $@

build/board_test: runtime/*.c runtime/*.h runtime/shim/*.h runtime/shim/*/*.h \
		include/*.h tests/console.h tests/board_test.c
	@mkdir -p build
	$(CC) $(TEST_CFLAGS) -DMDFW_UUID='"01234567-89ab-4cde-8f01-23456789abcd"' runtime/*.c \
		tests/board_test.c -lpthread -o $@

# As mdfw builds a firmware's sources: runtime/modelled.h first.
build/banks_test build/banks_mask_test: runtime/*.c runtime/*.h runtime/shim/*.h \
		runtime/shim/*/*.h include/*.h tests/console.h tests/banks_test.c tests/banks/*
	@mkdir -p build
	$(CC) $(TEST_CFLAGS) $(BANKS_FLAGS) -Itests/banks -include runtime/modelled.h \
		-c tests/banks/banks.c -o $@.o
	$(CC) $(TEST_CFLAGS) $(BANKS_FLAGS) -Itests/banks runtime/*.c $@.o \
		tests/banks_test.c -lpthread -o $@
build/banks_test: BANKS_FLAGS := -DVCSROM_PAGEWORK=1
build/banks_mask_test: BANKS_FLAGS := -DVCSROM_PAGEWORK=1 -DVCSROM_MASK=1 -DVCSROM_STUFF=1

build/channel_test build/durations_test: build/%: runtime/*.c runtime/*.h runtime/shim/*.h \
		runtime/shim/*/*.h include/*.h tests/console.h tests/%.c tests/banks/*
	@mkdir -p build
	$(CC) $(TEST_CFLAGS) $(BANKS_FLAGS) -Itests/banks runtime/*.c tests/banks/channel.c \
		tests/$*.c -lpthread -o $@
build/channel_test build/durations_test: BANKS_FLAGS := -DVCSROM_PAGEWORK=1 -DVCSROM_MASK=1 -DVCSROM_CHANNEL=1

# As mdfw builds a firmware's sources: runtime/modelled.h first.
build/handover_test: runtime/*.c runtime/*.h runtime/shim/*.h runtime/shim/*/*.h \
		include/*.h tests/console.h tests/handover_test.c tests/handover/* \
		examples/hello/firmware/romemul.h
	@mkdir -p build
	$(CC) $(TEST_CFLAGS) $(HANDOVER_FLAGS) -include runtime/modelled.h \
		-c tests/handover/handover.c -o $@.o
	$(CC) $(TEST_CFLAGS) $(HANDOVER_FLAGS) runtime/*.c $@.o \
		tests/handover_test.c -lpthread -o $@
build/handover_test: HANDOVER_FLAGS := -Itests/handover -Iexamples/hello/firmware \
	-DMDFW_HANDOVER_TRIGGER=0xFF0

build/bluepad32_test: runtime/*.c runtime/*.h runtime/shim/*.h runtime/shim/*/*.h \
		runtime/bluepad32/*.c runtime/bluepad32/shim/*.h runtime/bluepad32/shim/*/*.h \
		include/*.h tests/console.h tests/bluepad32_test.c
	@mkdir -p build
	$(CC) $(TEST_CFLAGS) -Iruntime/bluepad32/shim runtime/*.c runtime/bluepad32/*.c \
		tests/bluepad32_test.c -lpthread -o $@

# These two wait 10 s for a core that never stops: beside the others.
test: build/turns_test build/runtime_test build/main_test build/board_test \
		build/banks_test build/banks_mask_test build/channel_test build/durations_test \
		build/handover_test build/bluepad32_test \
		test-reboot
	rm -rf build/test-sd build/test-pads
	build/turns_test stuck & a=$$!; build/turns_test printing & b=$$!; \
		build/turns_test && wait $$a && wait $$b
	build/runtime_test build/test-sd
	build/main_test
	build/board_test
	build/banks_test
	build/banks_mask_test
	build/channel_test
	build/durations_test
	build/handover_test
	build/bluepad32_test build/test-pads

test-bluetooth: build/bluepad32_test
	rm -rf build/test-pads
	build/bluepad32_test build/test-pads

# Skipped without libslirp.
test-wifi:
	python3 tests/wifi_test.py

test-reboot: build/reboot_test build/images_test
	$(MDFW) build -f tests/reboot/mdfw.ini
	build/reboot_test tests/reboot/build/reboot.mdfw
	$(MDFW) build -f tests/images/app.ini
	$(MDFW) build -f tests/images/booster.ini
	$(MDFW) build -f tests/images/timed.ini
	build/images_test tests/images/build/app.mdfw tests/images/build/booster.mdfw
	build/images_test tests/images/build/app.mdfw tests/images/build/timed.mdfw timed

build/reboot_test build/images_test: build/%: tests/%.c include/emumd2600_plugin.h
	@mkdir -p build
	$(CC) -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Iinclude $< -ldl -o $@

stella:
	stella/build-stella.sh

clean:
	rm -rf build examples/*/build tests/*/build
