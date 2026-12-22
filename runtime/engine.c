/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: engine.c
 * Description: The model of the cartridge's bus engine: what stands for a
 *              firmware's romemul.c and its PIO programs, with the functions
 *              of romemul.h. It serves the firmware's own memory, read at
 *              each cycle, so what the firmware writes there is what the 6507
 *              reads. It says nothing of the real one's timing.
 *
 *              The pins of the port are here too: gpio_get_all() shows them.
 */
#include "engine.h"

#include "hardware/gpio.h"
#include "runtime.h"
#include "turns.h"

/* The firmware's own header, if it has one, checks these functions' types. */
#if __has_include("romemul.h")
#include "romemul.h"
#endif
#ifndef ROMEMUL_ROM_SIZE
#define ROMEMUL_ROM_SIZE 4096
typedef uint8_t RomemulEntry;
#endif

/* The board's pins, unless its header says otherwise. */
#ifndef ADDR_GPIO_BASE
#define ADDR_GPIO_BASE 6 /* A0 */
#endif
#ifndef CE_GPIO
#define CE_GPIO 30 /* A12 */
#endif
#define OFFSET_MASK (ROMEMUL_ROM_SIZE - 1u)
#define CE 0x1000u
#define BUS_PINS ((OFFSET_MASK << ADDR_GPIO_BASE) | (1u << CE_GPIO))

/* The state machines left beside the one that serves, and what each one's
 * FIFO holds: an event beyond that is lost, as `push noblock` loses it. */
#define WATCHERS 3
#define WATCH_DEPTH 4
/* A watcher does not look for about 1 us after an event: past the next cycle
 * (840 ns), so an address that stays is counted again after it. */
#define WATCH_BLIND 1

typedef struct {
  bool on;
  uint16_t addr;
  unsigned events;
  uint64_t blind_until;
} watch_t;

static const RomemulEntry *s_rom; /* what it serves; NULL: not started */
static watch_t s_watch[WATCHERS];
static uint16_t s_addr; /* the port: A0-A12 */

void mdfw_engine_reset(void) {
  s_rom = NULL;
  memset(s_watch, 0, sizeof(s_watch));
  s_addr = 0;
}

bool mdfw_engine_live(void) { return s_rom != NULL; }

void mdfw_engine_cycle(uint16_t addr) {
  s_addr = addr;
  if (!(addr & CE)) return;
  const uint64_t now = mdfw_cycle();
  for (int i = 0; i < WATCHERS; i++) {
    watch_t *w = &s_watch[i];
    if (!w->on || w->addr != (addr & OFFSET_MASK) || now <= w->blind_until) continue;
    w->blind_until = now + WATCH_BLIND;
    if (w->events < WATCH_DEPTH) w->events++;
    mdfw_wake(MDFW_POLL_WATCH + (unsigned)i);
  }
}

emumd2600_answer_t mdfw_engine_answer(void) {
  if (!s_rom || !(s_addr & CE)) return (emumd2600_answer_t){0, 0};
  return (emumd2600_answer_t){(uint8_t)s_rom[s_addr & OFFSET_MASK], 0xFF};
}

/* ------------------------------------------------------------------ */
/* romemul.h                                                            */
/* ------------------------------------------------------------------ */

bool romemul_start(const RomemulEntry *rom) {
  if (((uintptr_t)rom & (ROMEMUL_ROM_SIZE * sizeof(RomemulEntry) - 1u)) != 0 || s_rom) {
    return false;
  }
  s_rom = rom;
  return true;
}

void romemul_stop(void) { s_rom = NULL; }

/* Only slows the real one down. */
void romemul_setClkdiv(uint16_t intPart, uint8_t frac) {
  (void)intPart;
  (void)frac;
}

/* The number is the state machine's: 0 is the one that serves. */
int romemul_watchStart(uint32_t addr) {
  for (int i = 0; i < WATCHERS; i++) {
    if (s_watch[i].on) continue;
    s_watch[i] = (watch_t){.on = true, .addr = (uint16_t)(addr & OFFSET_MASK)};
    return i + 1;
  }
  return -1;
}

uint32_t romemul_watchTake(int watchSm) {
  if (watchSm < 1 || watchSm > WATCHERS) panic("romemul_watchTake(%d): no such watcher", watchSm);
  watch_t *w = &s_watch[watchSm - 1];
  if (!w->events) mdfw_idle(MDFW_POLL_WATCH + (unsigned)watchSm - 1u);
  const uint32_t events = w->events;
  w->events = 0;
  return events;
}

/* ------------------------------------------------------------------ */
/* The pins                                                             */
/* ------------------------------------------------------------------ */

/* What the pins off the port read: high, unless something says otherwise. */
uint32_t mdfw_gpio_inputs = 0xffffffffu;

static uint32_t pins(void) {
  return (mdfw_gpio_inputs & ~BUS_PINS) |
         (uint32_t)(s_addr & OFFSET_MASK) << ADDR_GPIO_BASE |
         (s_addr & CE ? 1u << CE_GPIO : 0u);
}

uint32_t gpio_get_all(void) {
  mdfw_idle(MDFW_POLL_BUS);
  return pins();
}

bool gpio_get(uint gpio) {
  if (gpio > 31) { /* the RP2350B's upper pins: nothing says what they read */
    mdfw_idle(MDFW_POLL_PINS);
    return true;
  }
  const uint32_t bit = 1u << gpio;
  mdfw_idle(bit & BUS_PINS ? MDFW_POLL_BUS : MDFW_POLL_PINS);
  return (pins() & bit) != 0;
}
