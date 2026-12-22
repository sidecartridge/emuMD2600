/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: banks.c
 * Description: Bank switching, for a firmware that has a banks.h: the model
 *              of its banks_start(). The firmware's own scheme says which
 *              reads switch and to which bank. As on the board, a watcher for
 *              each group of hotspots queues what the 6507 reads and core 1
 *              takes it and switches, before the next cycle; while core 1 is
 *              in a page work nothing is switched.
 *
 *              Whole banks switched by reads of the cartridge, and the
 *              counter: F8, F6, F4, EF, DF, BF, JANE, F0. A scheme with more
 *              (RAM, slices, low hotspots, FE, DPC+) is refused, and logged.
 */
#include "engine.h"
#include "hardware/clocks.h"
#include "pico.h"
#include "pico/multicore.h"
#include "turns.h"

#if __has_include("banks.h") && __has_include("romemul.h")
#include "banks.h"
#include "romemul.h"
#endif

#ifdef BANKS_GROUPS_MAX /* as tests/banks/banks.h, not another one */

#define OFFSET_MASK (ROMEMUL_ROM_SIZE - 1u)
#define CE 0x1000u
#define GROUPS 2       /* whole banks: two at most */
#define MACHINES 4     /* pio2's state machines: a start keeps its own */
#define REPORT_DEPTH 4 /* a state machine's FIFO; one more is lost */

typedef struct {
  uint32_t group;    /* the hotspots' address bits above the group's */
  uint32_t to_bank;  /* a hotspot less this is its bank */
  bool inside;       /* the address has not left the group since */
  uint16_t report[REPORT_DEPTH];
  unsigned count;
} watcher_t;

static watcher_t s_watcher[GROUPS];
static const RomemulEntry *s_banks;
static const BankScheme *s_scheme; /* NULL: not started */
static unsigned s_machines;        /* used by every start so far */
static uint32_t s_group_bits;      /* the first start's: the program is loaded once */

/* The firmware's banks.c has them; not all firmwares with a banks.h do. */
__attribute__((weak)) volatile BankStats vcsromBanks;

void mdfw_banks_reset(void) {
  s_scheme = NULL;
  s_machines = 0;
}

/* The bus is at `addr`: a visit to a group is one report, however long. */
void mdfw_banks_cycle(uint16_t addr) {
  if (!s_scheme) return;
  for (uint32_t g = 0; g < s_scheme->groups; g++) {
    watcher_t *w = &s_watcher[g];
    const bool inside =
        (addr & CE) && (addr & OFFSET_MASK) >> s_scheme->groupBits == w->group;
    if (inside && !w->inside && w->count < REPORT_DEPTH) {
      w->report[w->count++] = addr & OFFSET_MASK;
    }
    w->inside = inside;
  }
}

static bool reported(void) { return s_watcher[0].count || s_watcher[1].count; }
/* A counter's loop does not look at the command channel's pages. */
static bool something(void *arg) {
  (void)arg;
  return reported() || (mdfw_channel_waiting() && !s_scheme->counter);
}

/* The next report's bank, mapped; group 0's first. */
static uint32_t switch_bank(void) {
  watcher_t *w = &s_watcher[s_watcher[0].count ? 0 : 1];
  uint32_t bank = w->report[0] - w->to_bank;
  w->count--;
  memmove(w->report, w->report + 1, w->count * sizeof(w->report[0]));
  if (s_scheme->counter) {
    bank = bank ? s_scheme->banks : (vcsromBanks.current + 1u) % s_scheme->banks;
  }
  if (bank >= s_scheme->banks) {
    vcsromBanks.strays++;
    return bank;
  }
  mdfw_engine_serve(s_banks + bank * ROMEMUL_ROM_SIZE);
  vcsromBanks.current = bank;
  vcsromBanks.switches++;
  return bank;
}

#if defined(VCSROM_PAGEWORK) && (VCSROM_PAGEWORK != 0)
__attribute__((weak)) volatile PageWorkStats vcsromPageWork;
static BanksPageWork s_work;
void banks_setPageWork(BanksPageWork work) { s_work = work; }

static bool s_working;
bool mdfw_banks_working(void) { return s_working; }

/* Whether it was due. */
static bool page_work(uint32_t bank) {
  const BanksPageWork work = s_work;
  if (bank != 0 || !work || s_scheme->counter) return false;
  const uint64_t start = mdfw_cycle();
  s_working = true;
  work();
  s_working = false;
  /* In clk_sys cycles, of the emulated time it waited: it takes no other. */
  const uint32_t took =
      (uint32_t)((mdfw_cycle() - start) * clock_get_hz(clk_sys) / mdfw_clock_hz());
  vcsromPageWork.lastCycles = took;
  if (took > vcsromPageWork.maxCycles) vcsromPageWork.maxCycles = took;
  vcsromPageWork.calls++;
  if (reported()) vcsromPageWork.late++;
  return true;
}
#else
bool mdfw_banks_working(void) { return false; }
static bool page_work(uint32_t bank) {
  (void)bank;
  return false;
}
#endif

static void core1(void) {
  for (;;) {
    mdfw_wait(something, NULL, MDFW_NEVER);
    /* One report and then a byte, as the board goes round. */
    if (reported() && page_work(switch_bank())) continue;
    if (mdfw_channel_waiting() && !s_scheme->counter) mdfw_channel_take();
  }
}

static bool refused(const BankScheme *scheme, const char *why) {
  mdfw_log("banks_start: %s %s", scheme && scheme->name ? scheme->name : "a scheme", why);
  return false;
}

bool banks_start(const void *banks, const BankScheme *scheme) {
  if (!mdfw_engine_live() || !scheme || scheme->banks == 0) {
    return refused(scheme, "does not start: nothing is served yet, or it has no banks");
  }
  if (scheme->quarters || scheme->lowMask || scheme->ramSize || scheme->valueAddr ||
      scheme->dpc) {
    return refused(scheme, "is not modelled: it has more than whole banks switched by reads");
  }
  const uint32_t size = 1u << scheme->groupBits;
  if (scheme->groups < 1 || scheme->groups > GROUPS || scheme->groupBits < 1 ||
      scheme->groupBits > 7 || !mdfw_engine_aligned(banks, ROMEMUL_ROM_SIZE * sizeof(RomemulEntry)) ||
      (scheme->counter && ((scheme->banks & (scheme->banks - 1u)) || scheme->groups != 1))) {
    return refused(scheme, "does not fit the watchers");
  }
  if (s_machines && (s_group_bits != scheme->groupBits || s_machines + scheme->groups > MACHINES)) {
    return refused(scheme, "does not start: earlier starts keep their watchers");
  }
  s_machines += scheme->groups;
  s_group_bits = scheme->groupBits;
#if defined(VCSROM_CHANNEL) && (VCSROM_CHANNEL != 0)
  if (scheme->counter) mdfw_log("banks_start: %s's loop does not hear the command channel", scheme->name);
#endif
  memset(s_watcher, 0, sizeof(s_watcher));
#if defined(VCSROM_PAGEWORK) && (VCSROM_PAGEWORK != 0)
  s_working = false; /* core 1 may have been reset in one */
#endif
  for (uint32_t g = 0; g < scheme->groups; g++) {
    const uint32_t hotspot = banks_hotspot(scheme, g * size);
    s_watcher[g].group = hotspot >> scheme->groupBits;
    s_watcher[g].to_bank = hotspot - g * size;
  }
  s_banks = banks;
  s_scheme = scheme;
  vcsromBanks.current = scheme->start;
  multicore_launch_core1(core1);
  return true;
}

/* What a banks.c calls from the functions that these replace. */
__attribute__((weak)) volatile uint32_t *romemul_baseFifo(void) { return NULL; }
__attribute__((weak)) int romemul_hotspotGroupStart(uint32_t first, uint32_t bits) {
  (void)first;
  (void)bits;
  return -1;
}
__attribute__((weak)) int romemul_lowWatchStart(void) { return -1; }
__attribute__((weak)) bool romemul_quarterStart(const volatile uint32_t *table) {
  (void)table;
  return false;
}
__attribute__((weak)) volatile uint32_t *romemul_quarterRefreshFifo(void) { return NULL; }
__attribute__((weak)) uint32_t romemul_quarterRefreshWord(void) { return 0; }

#else
void mdfw_banks_reset(void) {}
void mdfw_banks_cycle(uint16_t addr) { (void)addr; }
bool mdfw_banks_working(void) { return false; }
#endif
