/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: durations.c
 * Description: See durations.h. After each turn the memory that is served is
 *              compared with what it was: what changed is that turn's work.
 */
#include "durations.h"

#include "engine.h"
#include "hardware/flash.h"
#include "pico.h"
#include "runtime.h"
#include "turns.h"

#if __has_include("romemul.h")
#include "romemul.h"
#endif
#ifndef ROMEMUL_ROM_SIZE
#define ROMEMUL_ROM_SIZE 4096
typedef uint8_t RomemulEntry;
#endif

/* mdfw.ini's [time], in microseconds. */
#ifndef MDFW_TIME
#define MDFW_TIME 0
#endif
#ifndef MDFW_TIME_WORK
#define MDFW_TIME_WORK 330
#endif
#ifndef MDFW_TIME_PAGE
#define MDFW_TIME_PAGE 80
#endif
#ifndef MDFW_TIME_BOOT
#define MDFW_TIME_BOOT 8000
#endif

/* A cold console reads its first byte this long after a board whose boot takes
 * BOOT_USUAL_US serves, on a PAL console. */
#define CONSOLE_US 14700
#define BOOT_USUAL_US 8000

/* As measured on the board: a sector, a block of 64 KB, a page of 256 bytes. */
#define ERASE_SECTOR_US 56200u
#define ERASE_BLOCK_US 238000u
#define PROGRAM_PAGE_US 496u
#define BLOCK_BYTES 65536u

static bool s_on;
static uint32_t s_work_us, s_page_us, s_boot_us;
static double s_slow;

/* What is served: the first program, the banks, and those of other starts. No
 * two have a byte in common. */
#define TABLES 4
typedef struct {
  const RomemulEntry *at; /* the firmware's own; NULL: none */
  size_t count;
  RomemulEntry *seen;  /* what was there after the last turn */
  RomemulEntry *shown; /* what the 6507 reads */
  uint8_t *flying;     /* the last work that writes it, plus 1; 0: it has landed */
  uint32_t *landed;    /* the number of the last work that did */
} table_t;
static table_t s_table[TABLES];
static unsigned s_next_table;

/* A work until its end. A core has one at a time, but a timer's callbacks have
 * theirs beside it. */
#define FLIGHTS 255 /* table_t.flying has one in a byte */
typedef struct {
  const RomemulEntry *at;
  RomemulEntry entry;
} write_t;
typedef struct {
  write_t *writes;
  size_t count, room; /* count 0: free */
  int core;
  uint32_t number; /* in the order that they began */
  uint64_t start, end;
  const RomemulEntry *read; /* the first one that the 6507 read in flight */
  uint16_t read_addr;
} flight_t;
static flight_t s_flight[FLIGHTS];
static uint32_t s_works;     /* the last one's number */
static uint64_t s_first_end; /* none lands before */

/* The entry that the 6507 reads in this cycle, if it is in flight. */
static const RomemulEntry *s_asked;

/* A whole number, or with a point if `point`; what else is there ends the run. */
static double option(const char *key, double def, bool point) {
  const char *text = mdfw_option(key);
  if (!text) return def;
  const size_t digits = strspn(text, point ? "0123456789." : "0123456789");
  char *end;
  const double value = strtod(text, &end);
  if (!digits || text[digits] || *end || value > 1e9 || (point && value == 0)) {
    mdfw_runtime_fault("%s=%s: %s", key, text, point ? "a number above 0" : "microseconds");
    return def;
  }
  return value;
}

static uint64_t cycles(double us) { return (uint64_t)us * mdfw_clock_hz() / 1000000u; }

void mdfw_time_power_on(bool cold) {
  s_on = mdfw_option_int("time", MDFW_TIME) != 0;
  s_work_us = (uint32_t)option("time.work", MDFW_TIME_WORK, false);
  s_page_us = (uint32_t)option("time.page", MDFW_TIME_PAGE, false);
  s_boot_us = (uint32_t)option("time.boot", MDFW_TIME_BOOT, false);
  s_slow = option("time.slow", 1, true);
  if (!mdfw_board->in_booster) mdfw_board->boot = cycles(s_on ? s_boot_us : BOOT_USUAL_US);
  if (cold) {
    const uint32_t us = CONSOLE_US + BOOT_USUAL_US;
    mdfw_board->console_at = !s_on ? MDFW_NEVER : us > s_boot_us ? cycles(us - s_boot_us) : 0;
  }
  if (s_on) {
    mdfw_board->declared_time |= mdfw_board->in_booster ? 2 : 1;
    mdfw_log("time: declared, not measured: a work %u us, a page work %u us, a boot %u us%s",
             (unsigned)(s_work_us * s_slow), (unsigned)(s_page_us * s_slow), (unsigned)s_boot_us,
             s_slow != 1 ? " (time.slow)" : "");
  } else if (s_slow != 1) {
    mdfw_log("time.slow does nothing: the project has no [time], and there is no time=1");
  }
}

bool mdfw_time_on(void) { return s_on; }


/* ------------------------------------------------------------------ */
/* What is served                                                       */
/* ------------------------------------------------------------------ */

static void forget(table_t *t) {
  free(t->seen);
  free(t->shown);
  free(t->flying);
  free(t->landed);
  *t = (table_t){0};
}

void mdfw_time_reset(void) {
  for (int i = 0; i < TABLES; i++) forget(&s_table[i]);
  for (int i = 0; i < FLIGHTS; i++) {
    free(s_flight[i].writes);
    s_flight[i] = (flight_t){0};
  }
  s_next_table = 0;
  s_works = 0;
  s_first_end = MDFW_NEVER;
  s_asked = NULL;
}

static table_t *table_of(const RomemulEntry *at) {
  for (int i = 0; i < TABLES; i++) {
    table_t *t = &s_table[i];
    if (t->at && at >= t->at && at < t->at + t->count) return t;
  }
  return NULL;
}

/* The new table has some of its entries, the first ones or the last: the rest may
 * be served still. */
static void keep_rest(table_t *t, size_t gone, bool first) {
  t->count -= gone;
  if (!t->count) {
    forget(t);
  } else if (first) {
    t->at += gone;
    memmove(t->seen, t->seen + gone, t->count * sizeof(*t->seen));
    memmove(t->shown, t->shown + gone, t->count * sizeof(*t->shown));
    memmove(t->flying, t->flying + gone, t->count);
    memmove(t->landed, t->landed + gone, t->count * sizeof(*t->landed));
  }
}

static void land_now(table_t *t, size_t i) {
  t->seen[i] = t->shown[i] = t->at[i];
  t->flying[i] = 0;
  t->landed[i] = s_works;
}

void mdfw_time_serve(const void *entries, size_t count, bool dark) {
  if (!s_on) return;
  const RomemulEntry *at = entries;
  table_t *in = table_of(at);
  if (in && at + count <= in->at + in->count) {
    for (size_t i = (size_t)(at - in->at); dark && i < (size_t)(at - in->at) + count; i++) {
      if (in->seen[i] != in->at[i]) land_now(in, i);
    }
    return;
  }
  const size_t bytes = count * sizeof(*at);
  table_t new = {.at = at, .count = count, .seen = malloc(bytes), .shown = malloc(bytes),
                 .flying = calloc(count, 1), .landed = malloc(count * sizeof(*new.landed))};
  if (!new.seen || !new.shown || !new.flying || !new.landed) panic("no memory for what is served");
  memcpy(new.seen, at, bytes);
  memcpy(new.shown, at, bytes);
  for (size_t i = 0; i < count; i++) new.landed[i] = s_works;
  /* What was served before goes on as it was, with what is in flight there. */
  for (int n = 0; n < TABLES; n++) {
    table_t *t = &s_table[n];
    size_t common = 0;
    for (size_t i = 0; i < t->count; i++) {
      if (&t->at[i] < at || &t->at[i] >= at + count) continue;
      common++;
      if (dark && t->seen[i] != t->at[i]) land_now(t, i);
      const size_t to = (size_t)(&t->at[i] - at);
      new.seen[to] = t->seen[i];
      new.shown[to] = t->shown[i];
      new.flying[to] = t->flying[i];
      new.landed[to] = t->landed[i];
    }
    if (common) keep_rest(t, common, t->at >= at);
  }
  unsigned free_one = 0;
  while (free_one < TABLES && s_table[free_one].at) free_one++;
  if (free_one == TABLES) free_one = s_next_table++ % TABLES;
  forget(&s_table[free_one]);
  s_table[free_one] = new;
}

void mdfw_time_unasked(void) { s_asked = NULL; }

uint32_t mdfw_time_entry(const void *entry) {
  const RomemulEntry *at = entry;
  const table_t *t = table_of(at);
  if (!t) return *at;
  const size_t i = (size_t)(at - t->at);
  if (t->flying[i]) s_asked = at;
  return t->shown[i];
}

void mdfw_time_landed(const void *entry) {
  const RomemulEntry *at = entry;
  table_t *t = s_on ? table_of(at) : NULL;
  if (t) land_now(t, (size_t)(at - t->at));
}

/* It would still land there. */
static bool writes(const flight_t *f, const RomemulEntry *at) {
  const table_t *t = table_of(at);
  if (!t || f->number <= t->landed[at - t->at]) return false;
  for (size_t w = 0; w < f->count; w++) {
    if (f->writes[w].at == at) return true;
  }
  return false;
}

void mdfw_time_taken(uint16_t addr) {
  for (flight_t *f = s_flight; s_asked && f < s_flight + FLIGHTS; f++) {
    if (!f->count || f->read == s_asked || !writes(f, s_asked)) continue;
    if (!f->read) {
      f->read = s_asked;
      f->read_addr = addr;
      continue;
    }
    mdfw_runtime_fault("the 6507 read $%04X and $%04X while core %d was writing them: a work of "
                       "%zu bytes that began %u us before",
                       0xE000u | f->read_addr, 0xE000u | addr, f->core, f->count,
                       (unsigned)((mdfw_cycle() - f->start) * 1000000u / mdfw_clock_hz()));
    break;
  }
  s_asked = NULL;
}

/* ------------------------------------------------------------------ */
/* Works                                                                */
/* ------------------------------------------------------------------ */

static void land(flight_t *f) {
  const uint8_t mine = (uint8_t)(f - s_flight + 1);
  for (size_t w = 0; w < f->count; w++) {
    table_t *t = table_of(f->writes[w].at);
    if (!t) continue;
    const size_t i = (size_t)(f->writes[w].at - t->at);
    if (f->number <= t->landed[i]) continue; /* a later work was shorter, or the board's loop wrote it */
    t->shown[i] = f->writes[w].entry;
    t->landed[i] = f->number;
    if (t->flying[i] == mine) t->flying[i] = 0;
  }
  f->count = 0;
  f->read = NULL;
}

void mdfw_time_land(void) {
  if (mdfw_cycle() < s_first_end) return;
  s_first_end = MDFW_NEVER;
  for (flight_t *f = s_flight; f < s_flight + FLIGHTS; f++) {
    if (f->count && f->end <= mdfw_cycle()) land(f);
    if (f->count && f->end < s_first_end) s_first_end = f->end;
  }
}

static void found(table_t *t, size_t i, flight_t *f) {
  if (f->count == f->room) {
    f->room = f->room ? 2 * f->room : 256;
    f->writes = realloc(f->writes, f->room * sizeof(*f->writes));
    if (!f->writes) panic("no memory for a work");
  }
  f->writes[f->count++] = (write_t){&t->at[i], t->at[i]};
  t->seen[i] = t->at[i];
  t->flying[i] = (uint8_t)(f - s_flight + 1);
}

/* What was written since the last time, if anything, is a new work of `us`. */
static bool look(int core, uint32_t us) {
  enum { CHUNK = 256 };
  flight_t *f = s_flight;
  while (f->count) {
    if (++f == s_flight + FLIGHTS) panic("more than %d works at once: they take too long", FLIGHTS);
  }
  for (int n = 0; n < TABLES; n++) {
    table_t *t = &s_table[n];
    for (size_t c = 0; c < t->count; c += CHUNK) {
      if (memcmp(t->seen + c, t->at + c, CHUNK * sizeof(*t->at)) == 0) continue;
      for (size_t i = c; i < c + CHUNK; i++) {
        if (t->seen[i] != t->at[i]) found(t, i, f);
      }
    }
  }
  f->core = core;
  f->start = mdfw_cycle();
  f->end = f->start + cycles(us * s_slow);
  if (!f->count) return false;
  f->number = ++s_works;
  if (f->end < s_first_end) s_first_end = f->end;
  return true;
}

void mdfw_time_worked(int core) {
  if (!s_on) return;
  mdfw_time_land();
  const bool waits = core == 1 && mdfw_banks_working(); /* in the middle of a page work */
  if (look(core, waits ? s_page_us : s_work_us) && !waits) {
    mdfw_core_busy(core, cycles(s_work_us * s_slow));
  }
  mdfw_time_land();
}

void mdfw_time_interrupted(void) {
  if (!s_on) return;
  mdfw_time_land();
  look(0, s_work_us);
  mdfw_time_land();
}

void mdfw_time_page(void) {
  if (!s_on) return;
  look(1, s_page_us);
  mdfw_wait(NULL, NULL, mdfw_cycle() + cycles(s_page_us * s_slow));
}

void mdfw_time_settle(void) {
  if (s_on && mdfw_turn_self() != MDFW_CONSOLE) mdfw_yield();
}

void mdfw_time_flash(uint32_t offset, size_t erased, size_t programmed) {
  if (!s_on) return;
  uint64_t us = (uint64_t)programmed / FLASH_PAGE_SIZE * PROGRAM_PAGE_US;
  while (erased) {
    const bool block = offset % BLOCK_BYTES == 0 && erased >= BLOCK_BYTES;
    const uint32_t bytes = block ? BLOCK_BYTES : FLASH_SECTOR_SIZE;
    us += block ? ERASE_BLOCK_US : ERASE_SECTOR_US;
    offset += bytes;
    erased -= bytes;
  }
  const int core = mdfw_turn_self();
  if (core == MDFW_CONSOLE) { /* a timer's callback: it is core 0's time */
    mdfw_core_busy(0, cycles((double)us * s_slow));
  } else {
    mdfw_time_settle();
    mdfw_wait(NULL, NULL, mdfw_cycle() + cycles((double)us * s_slow));
  }
}
