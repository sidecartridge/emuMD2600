/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: engine.h
 * Description: The bus engine's model (engine.c), as the runtime calls it.
 */
#ifndef MDFW_ENGINE_H
#define MDFW_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "emumd2600_plugin.h"

/* The port's pins, unless the board's header says. */
#ifndef ADDR_GPIO_BASE
#define ADDR_GPIO_BASE 6 /* A0 */
#endif
#ifndef CE_GPIO
#define CE_GPIO 30 /* A12 */
#endif

void mdfw_engine_reset(void);
bool mdfw_engine_live(void); /* romemul_start() was called */

/* One cycle with this address on the port (A0-A12); before the cores see it.
 * In a WSYNC the address stays for many. */
void mdfw_engine_cycle(uint16_t addr);
/* What the board drives at the end of the cycle on the port. */
emumd2600_answer_t mdfw_engine_answer(void);

/* Is this where the board's address pins can index it? The board needs a whole
 * bank's alignment (8 KB with the drive mask), but a computer's loader only
 * gives a page's: more than that is not checked. */
static inline bool mdfw_engine_aligned(const void *rom, size_t bank_bytes) {
  return (uintptr_t)rom % (bank_bytes < 4096 ? bank_bytes : 4096) == 0;
}

/* The bank that is served from now on (banks.c), in the whole window or in
 * `count` of its quarters from `first` on. The address on the port is looked
 * up again in it, well before the 6507 takes the byte, and
 * mdfw_engine_switched() says once that it was. mdfw_engine_changed(): so are
 * the bytes that are served, written meanwhile. */
#define MDFW_QUARTERS 4u
void mdfw_engine_serve(const void *bank);
void mdfw_engine_serve_quarters(uint32_t first, uint32_t count, const void *bank);
void mdfw_engine_changed(void);
bool mdfw_engine_switched(void);
/* Says once that a byte of the bus stuffing was used. */
bool mdfw_engine_stuffed(void);
/* The watchers of hotspots, a scheme's and the firmware's own, share pio2's
 * state machines, and its program, loaded for one width. Takes `count` and
 * returns the first; or -1 with those that `room` had left taken, as the board
 * takes them one by one. None is given back. */
#define MDFW_MACHINES 4u
int mdfw_engine_claim(uint32_t count, uint32_t bits, uint32_t room);
/* banks.c's part of a cycle, and of a reset. */
void mdfw_banks_cycle(uint16_t addr);
void mdfw_banks_reset(void);
bool mdfw_banks_working(void); /* core 1 is in a page work */
void mdfw_banks_stopped(void); /* core 1 was reset */

/* The command channel's capture (channel.c). On core 1: is there a byte to
 * take, and take it. */
void mdfw_channel_cycle(uint16_t addr);
void mdfw_channel_reset(void);
bool mdfw_channel_waiting(void);
void mdfw_channel_take(void);
/* What the firmware's capture reads while it takes one; false: not it. */
bool mdfw_channel_pins(uint32_t *pins);
bool mdfw_channel_counter(uint32_t *cycles);
/* What core 1's own loop is here. Returns if this is not one. */
void mdfw_channel_loop(void);

/* What the port's pins have (pins.c). */
uint16_t mdfw_engine_addr(void);
uint8_t mdfw_engine_data(void);
void mdfw_engine_set_data(uint8_t data);

#endif
