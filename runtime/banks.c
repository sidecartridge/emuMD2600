/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: banks.c
 * Description: Bank switching, for a firmware that has a banks.h: the model
 *              of its banks_start(). The firmware's own scheme says what
 *              switches and to which bank. As on the board, core 1 takes what
 *              the 6507 did and switches before the next cycle. It hears of it
 *              in one of two ways:
 *              - a watcher for each group of hotspots queues what is read
 *                there. While core 1 is in a page work nothing is switched.
 *              - core 1 follows the bus itself, for a byte that the 6507
 *                writes. The board has no line that says it is a write, and
 *                the byte is there only at the end of a cycle: core 1 takes the
 *                last one of a stay, all the cycles that an address lasts, once
 *                the address has changed.
 *
 *              The lines settling, and so a stay that is too short, are not
 *              here.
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
#define SLICE_BITS 4   /* vcsromBanks.current: a group's slice */
#define MASKED (sizeof(RomemulEntry) == 2)
#define DRIVEN 0xFF00u /* an entry's pins, with the mask */
#define REPORT_DEPTH 4 /* a state machine's FIFO; one more is lost */

typedef struct {
  uint32_t group;    /* the hotspots' address bits above the group's */
  uint32_t to_bank;  /* a hotspot less this is its bank */
  bool inside;       /* the address has not left the group since */
  uint16_t report[REPORT_DEPTH];
  unsigned count;
} watcher_t;

/* DPC+'s data fetchers, and where the 6507 reads each one's byte. */
#define FETCHERS 8u
#define FETCHER_DATA 0x008u

/* The loop that a scheme has on core 1, and what it looks at. */
typedef enum {
  HOTSPOTS, /* reads of the cartridge: F8, F6, F4, EF, DF, BF, JANE */
  COUNTER,  /* each one is the next bank: F0 */
  LOW,      /* accesses with A12 low: UA, 0840 */
  SLICES,   /* hotspots, each group for its quarters of the window: E0 */
  RAM,      /* from here on core 1 follows the bus. Hotspots, and the RAM's
             * write port: the Superchip, FA, CV */
  VALUE,    /* the slice is the byte at an address with A12 low: 3F */
  NEXT,     /* the bank is in the byte after an access to one: FE */
  DPC       /* hotspots, and DPC+'s data fetchers */
} kind_t;

static watcher_t s_watcher[MACHINES];
static uint32_t s_watchers; /* in use */
static kind_t s_kind;
static const RomemulEntry *s_banks;
static const BankScheme *s_scheme; /* NULL: not started */
static unsigned s_machines;        /* used by every start so far */
static uint32_t s_group_bits;      /* the first start's: the program is loaded once */
static bool s_quarters;            /* a start had slices: there is no second one */

/* The firmware's banks.c has them; not all firmwares with a banks.h do. */
__attribute__((weak)) volatile BankStats vcsromBanks;

void mdfw_banks_reset(void) {
  s_scheme = NULL;
  s_machines = 0;
  s_quarters = false;
}

/* The stay on the port, and the last one that ended, for core 1 to take. */
typedef struct {
  uint16_t addr; /* A0-A12 */
  uint32_t cycles;
  uint8_t data; /* the bus's at its end */
} stay_t;
static stay_t s_stay, s_ended;
static bool s_has_ended;

static void queue(watcher_t *w, uint16_t addr) {
  if (w->count < REPORT_DEPTH) w->report[w->count++] = addr & OFFSET_MASK;
}

static bool within(uint16_t addr, uint32_t first, uint32_t size) {
  return (addr & CE) && (addr & OFFSET_MASK) - first < size;
}

/* What core 1 follows. One that it has no use for does not wake it. */
static bool s_next; /* FE: the stay after an access to valueAddr decides */
static bool followed(uint16_t addr) {
  switch (s_kind) {
    case RAM: return within(addr, s_scheme->ramWrite, s_scheme->ramSize);
    case VALUE: return addr == s_scheme->valueAddr;
    case NEXT: return s_next || addr == s_scheme->valueAddr;
    case DPC:
      return within(addr, FETCHER_DATA, FETCHERS) ||
             within(addr, s_scheme->regWrite, s_scheme->regWriteSize);
    default: return false;
  }
}

/* The bank whose hotspot with A12 low this is, or none of them. */
static uint32_t low_bank(uint32_t offset) {
  uint32_t b = 0;
  while (b < s_scheme->banks && ((offset ^ banks_hotspot(s_scheme, b)) & s_scheme->lowMask)) b++;
  return b;
}

/* The bus is at `addr`: a visit to a group is one report, however long. */
void mdfw_banks_cycle(uint16_t addr) {
  if (!s_scheme) return;
  if (addr == s_stay.addr) {
    s_stay.cycles++;
  } else {
    s_ended = s_stay;
    s_ended.data = mdfw_engine_data(); /* still the last cycle's */
    s_has_ended = followed(s_ended.addr);
    s_stay = (stay_t){.addr = addr, .cycles = 1};
  }
  for (uint32_t g = 0; g < s_watchers; g++) {
    watcher_t *w = &s_watcher[g];
    /* With A12 low the group is all of it: only the first address of a run of
     * accesses outside the cartridge is seen, where Stella looks at each. */
    const bool inside = s_kind == LOW ? !(addr & CE)
                                      : (addr & CE) && (addr & OFFSET_MASK) >> s_group_bits == w->group;
    const bool seen = inside && !w->inside;
    if (seen && (s_kind != LOW || low_bank(addr) < s_scheme->banks)) queue(w, addr);
    w->inside = inside;
  }
}

static bool reported(void) {
  for (uint32_t g = 0; g < s_watchers; g++) {
    if (s_watcher[g].count) return true;
  }
  return false;
}
/* Only the hotspots' plain loop looks at the command channel's pages. */
static bool heard(void) { return s_kind == HOTSPOTS && mdfw_channel_waiting(); }
static bool something(void *arg) {
  (void)arg;
  return reported() || s_has_ended || heard();
}

static uint32_t take(watcher_t *w) {
  const uint32_t report = w->report[0];
  w->count--;
  memmove(w->report, w->report + 1, w->count * sizeof(w->report[0]));
  return report;
}

static void map(uint32_t bank) {
  /* FE's loop gives only a bank that is not the one it believes is there: after
   * a second start that may be wrong, on the board too. */
  if (s_kind != NEXT || bank != vcsromBanks.current) {
    mdfw_engine_serve(s_banks + bank * ROMEMUL_ROM_SIZE);
  }
  vcsromBanks.current = bank;
  vcsromBanks.switches++;
}

/* A slice has a 4 KB frame that shows it in every quarter that switches. */
static void show(uint32_t group, uint32_t slice) {
  mdfw_engine_serve_quarters(group * s_scheme->quarters, s_scheme->quarters,
                             s_banks + slice * ROMEMUL_ROM_SIZE);
}

/* The next report of a hotspot, group 0's first: its bank or slice, shown. */
static uint32_t switch_bank(void) {
  uint32_t g = 0;
  while (!s_watcher[g].count) g++;
  uint32_t bank = take(&s_watcher[g]);
  bank = s_kind == LOW ? low_bank(bank) : bank - s_watcher[g].to_bank;
  if (s_kind == COUNTER) {
    bank = bank ? s_scheme->banks : (vcsromBanks.current + 1u) % s_scheme->banks;
  } else if (s_kind == SLICES) {
    bank -= g << s_group_bits;
  }
  if (bank >= s_scheme->banks) {
    vcsromBanks.strays++;
  } else if (s_kind == SLICES) {
    const uint32_t shift = g * SLICE_BITS;
    show(g, bank);
    vcsromBanks.current = (vcsromBanks.current & ~(((1u << SLICE_BITS) - 1u) << shift)) | bank << shift;
    vcsromBanks.switches++;
  } else {
    map(bank);
  }
  return bank;
}

/* ---- What core 1 reads from the bus itself ----------------------------- */

__attribute__((weak)) volatile ScStats vcsromSuperchip;
__attribute__((weak)) volatile DpcStats vcsromDpc;
__attribute__((weak)) const uint8_t *banks_dpcDisplay(void) { return NULL; }

/* A byte that is read at `offset` of every bank from now on. */
static void put(uint32_t offset, uint8_t byte) {
  for (uint32_t b = 0; b < s_scheme->banks; b++) {
    ((RomemulEntry *)s_banks)[b * ROMEMUL_ROM_SIZE + offset] = (RomemulEntry)(DRIVEN | byte);
  }
  mdfw_engine_changed();
}

/* The registers that the board serves, as Stella's CartDPCPlus.cxx has them. */
#define FETCHER_LOW 0x050u
#define FETCHER_PUSH 0x060u
#define FETCHER_HIGH 0x068u
#define FETCHER_WRITE 0x078u
#define DISPLAY_MASK 0xFFFu
static uint8_t *s_display;            /* the firmware's */
static uint32_t s_counter[FETCHERS];  /* where in it each fetcher is */
static uint32_t s_advanced;           /* a bit for each fetcher just read */

static void fetch(uint32_t f) { put(FETCHER_DATA + f, s_display[s_counter[f]]); }

static void fetcher_write(uint32_t offset, uint8_t byte) {
  const uint32_t f = offset % FETCHERS;
  uint32_t *at = &s_counter[f];
  uint32_t written = DISPLAY_MASK + 1u; /* none */
  switch (offset - f) {
    case FETCHER_LOW: *at = (*at & 0xF00u) | byte; break;
    case FETCHER_HIGH: *at = (byte & 0xFu) << 8 | (*at & 0xFFu); break;
    case FETCHER_PUSH:
      written = *at = (*at - 1u) & DISPLAY_MASK;
      s_display[written] = byte;
      break;
    case FETCHER_WRITE:
      written = *at;
      s_display[written] = byte;
      *at = (written + 1u) & DISPLAY_MASK;
      break;
    default: vcsromDpc.ignored++; return;
  }
  for (uint32_t other = 0; other < FETCHERS; other++) {
    if (other == f || s_counter[other] == written) fetch(other);
  }
  vcsromDpc.writes++;
}

/* The fetchers just read: each one's next byte, once the address has left it. */
static void fetchers_read(void) {
  for (uint32_t g = s_scheme->groups; g < s_watchers; g++) {
    if (!s_watcher[g].count) continue;
    const uint32_t f = (take(&s_watcher[g]) - FETCHER_DATA) % FETCHERS;
    s_counter[f] = (s_counter[f] + 1u) & DISPLAY_MASK;
    s_advanced |= 1u << f;
    vcsromDpc.reads++;
  }
}

/* A stay on an address that the 6507 writes, read or written. One followed at
 * once by another of them is not taken: it is the 6507 on its way there (an
 * index that crosses a page), or the lines settling. */
static bool on_its_way(const stay_t *stay) {
  if (s_kind == RAM) {
    if (!within(s_stay.addr, s_scheme->ramWrite, s_scheme->ramSize)) return false;
    vcsromSuperchip.rejects++;
    return true;
  }
  if (!within(s_stay.addr, s_scheme->regWrite, s_scheme->regWriteSize)) return false;
  vcsromDpc.rejects++;
  vcsromDpc.rejectAddr = (uint32_t)(stay->addr & OFFSET_MASK) << ADDR_GPIO_BASE | 1u << CE_GPIO;
  vcsromDpc.rejectCycles = 0;
  return true;
}

static void take_stay(const stay_t *stay) {
  const uint32_t offset = stay->addr & OFFSET_MASK;
  if (s_kind == RAM) {
    if (on_its_way(stay)) return;
    put(s_scheme->ramRead + offset - s_scheme->ramWrite, stay->data);
    vcsromSuperchip.writes++;
  } else if (s_kind == VALUE) {
    const uint32_t slice = stay->data & (s_scheme->banks - 1u);
    show(0, slice);
    vcsromBanks.current = slice;
    vcsromBanks.switches++;
  } else if (s_kind == NEXT) {
    /* Two accesses to valueAddr in a row: the second one's byte. */
    s_next = !s_next && stay->cycles < 2;
    if (s_next) return;
    map((stay->data >> s_scheme->valueShift ^ s_scheme->valueXor) & (s_scheme->banks - 1u));
  } else if (offset - FETCHER_DATA < FETCHERS) {
    const uint32_t f = offset - FETCHER_DATA;
    if (s_advanced & 1u << f) fetch(f);
    s_advanced &= ~(1u << f);
  } else if (!on_its_way(stay)) {
    fetcher_write(offset, stay->data);
  }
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
  if (bank != 0 || !work || s_kind != HOTSPOTS) return false;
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
    /* A write is there as the address changes, before the next is reported. */
    if (s_has_ended) take_stay(&s_ended);
    s_has_ended = false;
    if (s_kind == DPC) fetchers_read();
    /* One report and then a byte, as the board goes round. */
    if (reported() && page_work(switch_bank())) continue;
    if (heard()) mdfw_channel_take();
  }
}

static bool refused(const BankScheme *scheme, const char *why) {
  mdfw_log("banks_start: %s %s", scheme && scheme->name ? scheme->name : "a scheme", why);
  return false;
}

/* The board's own order: what an earlier one takes, a later one does not see. */
static kind_t kind_of(const BankScheme *s) {
  if (s->lowMask) return LOW;
  if (s->quarters) return s->valueAddr ? VALUE : SLICES;
  if (s->valueAddr) return NEXT;
  if (s->dpc) return DPC;
  if (s->ramSize) return RAM;
  return s->counter ? COUNTER : HOTSPOTS;
}

/* Why the board's does not start; NULL: it does. */
static const char *misfit(const BankScheme *s, kind_t kind, uint32_t watchers) {
  const bool power_of_2 = !(s->banks & (s->banks - 1u));
  const uint32_t most = kind == SLICES || kind == VALUE ? BANKS_GROUPS_MAX : GROUPS;
  if (s->groups > most || (s->groups && kind == LOW) ||
      (!s->groups && kind != LOW && kind != RAM && kind != NEXT)) {
    return "has groups of hotspots that do not fit the watchers";
  }
  if (watchers && kind != LOW && (s->groupBits < 1 || s->groupBits > 7)) {
    return "has a group of hotspots that does not fit a watcher";
  }
  if (kind >= SLICES && !MASKED) { /* and slices are looked up as entries of 16 bits */
    return "needs the drive mask (VCSROM_MASK)";
  }
  if ((kind == COUNTER || kind == VALUE || kind == NEXT) && !power_of_2) {
    return "needs a number of banks that is a power of two";
  }
  if (kind == COUNTER && s->groups != 1) return "is a counter with more than one hotspot";
  if (kind == LOW && s->banks != 2) return "has hotspots with A12 low, and not two banks";
  if (kind == NEXT && !s->valueNext) return "has whole banks, and a value that needs slices";
  if (s->quarters * s->groups >= MDFW_QUARTERS) return "leaves no quarter of the window fixed";
  if (kind == DPC && !banks_dpcDisplay()) return "has no display data: banks_dpcDisplay()";
  return NULL;
}

bool banks_start(const void *banks, const BankScheme *scheme) {
  if (!mdfw_engine_live() || !scheme || scheme->banks == 0) {
    return refused(scheme, "does not start: nothing is served yet, or it has no banks");
  }
  const kind_t kind = kind_of(scheme);
  const uint32_t watchers = kind == LOW ? 1 : kind == VALUE || kind == NEXT ? 0
                            : scheme->groups + (kind == DPC ? 2u : 0);
  const char *why = misfit(scheme, kind, watchers);
  if (why) return refused(scheme, why);
  if (!mdfw_engine_aligned(banks, ROMEMUL_ROM_SIZE * sizeof(RomemulEntry))) {
    return refused(scheme, "does not start: its banks are not aligned");
  }
  /* A watcher's program is loaded once, for one width. The one for A12 low is
   * loaded by each start, and only two fit. */
  const uint32_t bits = kind == LOW ? 0 : scheme->groupBits;
  const uint32_t room = kind == LOW ? 2 : MACHINES;
  if (watchers && s_machines && (s_group_bits != bits || s_machines + watchers > room)) {
    return refused(scheme, "does not start: earlier starts keep their watchers");
  }
  if (scheme->quarters && s_quarters) {
    return refused(scheme, "does not start: an earlier start keeps the quarters");
  }
  s_quarters = s_quarters || scheme->quarters;
  if (watchers) {
    s_machines += watchers;
    s_group_bits = bits;
  }
#if defined(VCSROM_CHANNEL) && (VCSROM_CHANNEL != 0)
  if (kind != HOTSPOTS) mdfw_log("banks_start: %s's loop does not hear the command channel", scheme->name);
#endif
  s_banks = banks;
  s_scheme = scheme;
  s_kind = kind;
  s_watchers = watchers;
  memset(s_watcher, 0, sizeof(s_watcher));
#if defined(VCSROM_PAGEWORK) && (VCSROM_PAGEWORK != 0)
  s_working = false; /* core 1 may have been reset in one */
#endif
  for (uint32_t g = 0; g < watchers && kind != LOW; g++) {
    const uint32_t first = g << bits;
    const uint32_t hotspot = g < scheme->groups ? banks_hotspot(scheme, first)
                                                : FETCHER_DATA + ((g - scheme->groups) << bits);
    s_watcher[g].group = hotspot >> bits;
    s_watcher[g].to_bank = hotspot - first;
  }
  s_stay = (stay_t){.addr = mdfw_engine_addr(), .cycles = 1};
  if (kind == LOW) s_watcher[0].inside = !(s_stay.addr & CE); /* it waits for A12 first */
  s_has_ended = s_next = false;
  s_advanced = 0;
  vcsromBanks.current = scheme->start;
  if (scheme->quarters) {
    const uint32_t bits_used = scheme->groups * SLICE_BITS;
    vcsromBanks.current &= (1u << bits_used) - 1u;
    mdfw_engine_serve(banks); /* the quarters that are fixed: any frame's */
    for (uint32_t g = 0; g < scheme->groups; g++) {
      show(g, vcsromBanks.current >> g * SLICE_BITS & ((1u << SLICE_BITS) - 1u));
    }
  }
  if (kind == DPC) {
    s_display = (uint8_t *)banks_dpcDisplay(); /* const only for who reads it */
    for (uint32_t f = 0; f < FETCHERS; f++) {
      s_counter[f] = 0;
      fetch(f);
    }
  }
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
