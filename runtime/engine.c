/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: engine.c
 * Description: The model of the cartridge's bus engine: what stands for a
 *              firmware's romemul.c and its PIO programs, with the functions
 *              of romemul.h. It serves the firmware's own memory, read at
 *              each cycle, so what the firmware writes there is what the 6507
 *              reads: at once, or in its time (durations.h). It says nothing
 *              of the real one's timing.
 */
#include "engine.h"

#include "durations.h"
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

/* A watcher of 2^bits hotspots, of the firmware's own (banks.c has a scheme's):
 * the address is reported when the bus arrives at the group, and not again
 * until it has left it. */
typedef struct {
  bool on, inside;
  uint16_t group;
  uint32_t count;
  uint16_t fifo[WATCH_DEPTH];
} group_t;
#define GROUP_BITS_MAX 7u
#define GROUP_POLL(sm) (MDFW_POLL_WATCH + WATCHERS + (unsigned)(sm))

/* Bus stuffing: when A12 falls onto $40-$7F, the TIA's mirror, the next byte of
 * a stream pulls low the lines where it has a 0, until A12 is high again. The
 * board has no line that says a write, so a read there takes a byte too; and it
 * looks at the first cycle alone. Four bytes are read ahead. */
#define STUFF_DEPTH 4u
#define STUFF_POLL_LEFT GROUP_POLL(MDFW_MACHINES)
#define STUFF_POLL_LEVEL (STUFF_POLL_LEFT + 1u)
typedef struct {
  bool claimed, on, watching;
  bool armed; /* it has seen A12 high since the last time that it looked */
  const uint8_t *next;
  uint32_t left, count;
  uint8_t fifo[STUFF_DEPTH];
  uint8_t low; /* the lines that it holds */
  bool used;   /* a byte, since mdfw_engine_stuffed() */
} stuff_t;

#define QUARTER (ROMEMUL_ROM_SIZE / MDFW_QUARTERS)
static const RomemulEntry *s_rom[MDFW_QUARTERS]; /* what each serves; NULL: not started */
static watch_t s_watch[WATCHERS];
static group_t s_group[MDFW_MACHINES];
static stuff_t s_stuff;
static uint32_t s_machines, s_group_bits; /* taken, and what the program has */
static uint16_t s_addr; /* the port: A0-A12 */
static uint8_t s_data;
static bool s_switched;

void mdfw_engine_reset(void) {
  memset(s_rom, 0, sizeof(s_rom));
  memset(s_watch, 0, sizeof(s_watch));
  memset(s_group, 0, sizeof(s_group));
  s_stuff = (stuff_t){0};
  s_machines = s_group_bits = 0;
  s_addr = 0;
  s_data = 0;
  s_switched = false;
  mdfw_banks_reset();
  mdfw_channel_reset();
  mdfw_time_reset();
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

bool mdfw_engine_stuffed(void) {
  const bool used = s_stuff.used;
  s_stuff.used = false;
  return used;
}

bool mdfw_engine_live(void) { return s_rom[0] != NULL; }

int mdfw_engine_claim(uint32_t count, uint32_t bits, uint32_t room) {
  if (s_machines && s_group_bits != bits) return -1;
  const uint32_t left = room > s_machines ? room - s_machines : 0;
  s_machines += count < left ? count : left;
  s_group_bits = bits;
  if (count > left) return -1;
  return (int)(s_machines - count);
}

static void watch_groups(uint16_t addr) {
  for (uint32_t sm = 0; sm < s_machines; sm++) {
    group_t *g = &s_group[sm];
    if (!g->on) continue;
    const bool was = g->inside;
    g->inside = (addr & CE) && (addr & OFFSET_MASK) >> s_group_bits == g->group;
    if (!g->inside || was) continue;
    if (g->count < WATCH_DEPTH) g->fifo[g->count++] = addr & OFFSET_MASK;
    mdfw_wake(GROUP_POLL(sm));
  }
}

static void stuff_fill(void) {
  while (s_stuff.left && s_stuff.count < STUFF_DEPTH) {
    s_stuff.fifo[s_stuff.count++] = *s_stuff.next++;
    s_stuff.left--;
  }
  mdfw_wake(STUFF_POLL_LEFT);
  mdfw_wake(STUFF_POLL_LEVEL);
}

static void stuff_cycle(uint16_t addr) {
  if (addr & CE) {
    s_stuff.low = 0;
    s_stuff.armed |= s_stuff.watching;
    return;
  }
  if (!s_stuff.watching || !s_stuff.armed) return;
  s_stuff.armed = false;
  if ((addr & 0xC0) != 0x40 || !s_stuff.count) return;
  s_stuff.low = (uint8_t)~s_stuff.fifo[0];
  s_stuff.used = true;
  s_stuff.count--;
  memmove(s_stuff.fifo, s_stuff.fifo + 1, s_stuff.count);
  stuff_fill();
}

void mdfw_engine_cycle(uint16_t addr) {
  s_addr = addr;
  mdfw_time_land();
  mdfw_banks_cycle(addr);
  mdfw_channel_cycle(addr);
  watch_groups(addr);
  stuff_cycle(addr);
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
  mdfw_time_unasked();
  if (!mdfw_engine_live()) return (emumd2600_answer_t){0, 0};
  if (!(s_addr & CE)) return (emumd2600_answer_t){0, s_stuff.low};
  const uint32_t offset = s_addr & OFFSET_MASK;
  const RomemulEntry *at = &s_rom[offset / QUARTER][offset];
  const RomemulEntry e = mdfw_time_on() ? (RomemulEntry)mdfw_time_entry(at) : *at;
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
  mdfw_time_serve(rom, ROMEMUL_ROM_SIZE, true);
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
  if (w->events) mdfw_found(MDFW_POLL_WATCH + (unsigned)watchSm - 1u);
  const uint32_t events = w->events;
  w->events = 0;
  return events;
}

int romemul_hotspotGroupStart(uint32_t first, uint32_t bits) {
  if (bits < 1 || bits > GROUP_BITS_MAX || first & ((1u << bits) - 1u)) return -1;
  const int sm = mdfw_engine_claim(1, bits, MDFW_MACHINES);
  if (sm >= 0) s_group[sm] = (group_t){.on = true, .group = (uint16_t)((first & OFFSET_MASK) >> bits)};
  return sm;
}
int romemul_hotspotStart(uint32_t first) { return romemul_hotspotGroupStart(first, 2); }

static group_t *group_of(PIO pio, uint sm) {
  if (pio != pio2 || sm >= MDFW_MACHINES || !s_group[sm].on) {
    panic("the FIFO of a state machine that is not modelled: pio%d, %u", (int)(pio - pio0), sm);
  }
  return &s_group[sm];
}

bool pio_sm_is_rx_fifo_empty(PIO pio, uint sm) {
  const group_t *g = group_of(pio, sm);
  if (!g->count) mdfw_idle(GROUP_POLL(sm));
  return !g->count;
}

uint32_t pio_sm_get(PIO pio, uint sm) {
  group_t *g = group_of(pio, sm);
  if (!g->count) return 0;
  mdfw_found(GROUP_POLL(sm));
  const uint32_t addr = g->fifo[0];
  g->count--;
  memmove(g->fifo, g->fifo + 1, g->count * sizeof(g->fifo[0]));
  return addr;
}

void romemul_stuffWatch(bool enabled) {
  s_stuff.watching = s_stuff.on && enabled;
  s_stuff.armed |= s_stuff.watching && s_addr & CE;
}

/* On the board too, the engine that lets the pins go to the stuffing is a
 * build's, and it has no drive mask. */
bool romemul_stuffStart(void) {
#if !defined(VCSROM_STUFF) || (VCSROM_STUFF == 0)
  panic("romemul_stuffStart(): the build has no VCSROM_STUFF");
#else
  if (sizeof(RomemulEntry) != 1) panic("romemul_stuffStart(): not with the drive mask");
  if (!mdfw_engine_live() || s_stuff.claimed) return false;
  s_stuff.claimed = true;
  /* Its watcher's program does not fit beside the hotspots', nor theirs beside
   * it (a width that is not theirs): what it had taken by then stays taken. */
  const bool fits = s_machines == 0;
  if (s_machines < MDFW_MACHINES) s_machines++;
  s_stuff.on = fits;
  romemul_stuffWatch(fits);
  return fits;
#endif
}

void romemul_stuffStream(const uint8_t *bytes, uint32_t count) {
  if (!s_stuff.on) return;
  s_stuff.next = bytes;
  s_stuff.left = count;
  s_stuff.count = 0;
  stuff_fill();
}

/* A 0 is an answer and takes no time, but a loop may wait for the first byte. */
uint32_t romemul_stuffLeft(void) {
  if (s_stuff.left) mdfw_idle(STUFF_POLL_LEFT);
  else mdfw_spin_on(STUFF_POLL_LEFT);
  return s_stuff.left;
}

uint32_t romemul_stuffFifoLevel(void) {
  if (s_stuff.count) mdfw_idle(STUFF_POLL_LEVEL);
  else mdfw_spin_on(STUFF_POLL_LEVEL);
  return s_stuff.count;
}
