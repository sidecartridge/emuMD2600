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
 */
#include "engine.h"

#include "hardware/pio.h"
#include "pico.h"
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

/* An entry is a byte, driven, or with the drive mask 16 bits: the byte, and
 * above it the pins that are driven. */
#define ENTRY_DRIVE(e) (sizeof(RomemulEntry) == 1 ? 0xFFu : (uint32_t)(e) >> 8 & 0xFFu)

pio_hw_t mdfw_pio_hw[3];

#define OFFSET_MASK (ROMEMUL_ROM_SIZE - 1u)
#define CE 0x1000u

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

#define QUARTER (ROMEMUL_ROM_SIZE / MDFW_QUARTERS)
static const RomemulEntry *s_rom[MDFW_QUARTERS]; /* what each serves; NULL: not started */
static watch_t s_watch[WATCHERS];
static uint16_t s_addr; /* the port: A0-A12 */
static uint8_t s_data;
static bool s_switched;

void mdfw_engine_reset(void) {
  memset(s_rom, 0, sizeof(s_rom));
  memset(s_watch, 0, sizeof(s_watch));
  s_addr = 0;
  s_data = 0;
  s_switched = false;
  mdfw_banks_reset();
  mdfw_channel_reset();
}

uint16_t mdfw_engine_addr(void) { return s_addr; }
uint8_t mdfw_engine_data(void) { return s_data; }
void mdfw_engine_set_data(uint8_t data) { s_data = data; }

void mdfw_engine_serve_quarters(uint32_t first, uint32_t count, const void *bank) {
  if (!mdfw_engine_live()) return;
  for (uint32_t q = first; q < first + count; q++) s_rom[q] = bank;
  s_switched = true;
}
void mdfw_engine_serve(const void *bank) { mdfw_engine_serve_quarters(0, MDFW_QUARTERS, bank); }
void mdfw_engine_changed(void) { s_switched = true; }

bool mdfw_engine_switched(void) {
  const bool switched = s_switched;
  s_switched = false;
  return switched;
}

bool mdfw_engine_live(void) { return s_rom[0] != NULL; }

void mdfw_engine_cycle(uint16_t addr) {
  s_addr = addr;
  mdfw_banks_cycle(addr);
  mdfw_channel_cycle(addr);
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
  if (!mdfw_engine_live() || !(s_addr & CE)) return (emumd2600_answer_t){0, 0};
  const uint32_t offset = s_addr & OFFSET_MASK;
  const RomemulEntry e = s_rom[offset / QUARTER][offset];
  return (emumd2600_answer_t){(uint8_t)e, (uint8_t)ENTRY_DRIVE(e)};
}

/* ------------------------------------------------------------------ */
/* romemul.h                                                            */
/* ------------------------------------------------------------------ */

bool romemul_start(const RomemulEntry *rom) {
  if (!mdfw_engine_aligned(rom, ROMEMUL_ROM_SIZE * sizeof(RomemulEntry)) || mdfw_engine_live()) {
    return false;
  }
  for (uint32_t q = 0; q < MDFW_QUARTERS; q++) s_rom[q] = rom;
  return true;
}

void romemul_stop(void) { memset(s_rom, 0, sizeof(s_rom)); }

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
