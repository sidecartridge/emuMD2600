/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: turns_test.c
 * Description: Checks how the 6507 and the two cores take turns
 *              (runtime/turns.h), one rule at a time, and that a core
 *              stops at power-off whatever it waits for. Nothing here
 *              waits in real time: after a bus call every core has given
 *              its turn back, or the test fails.
 */
#include <pthread.h>
#include <time.h>

#include "console.h"
#include "hardware/gpio.h"
#include "hardware/structs/m33.h"
#include "hardware/structs/sio.h"
#include "hardware/pio.h"
#include "hardware/watchdog.h"
#include "pico/multicore.h"
#include "pico/rand.h"
#include "pico/stdlib.h"
#include "pico/sync.h"
#include "turns.h"

extern bool romemul_start(const uint8_t *rom);
extern int romemul_hotspotStart(uint32_t first);
extern int romemul_hotspotGroupStart(uint32_t first, uint32_t bits);
extern bool romemul_stuffStart(void);
extern void romemul_stuffStream(const uint8_t *bytes, uint32_t count);
extern void romemul_stuffWatch(bool enabled);
extern uint32_t romemul_stuffLeft(void);
extern uint32_t romemul_stuffFifoLevel(void);
extern int romemul_watchStart(uint32_t addr);
extern uint32_t romemul_watchTake(int watch);

static uint8_t s_rom[4096] __attribute__((aligned(4096)));
static void serve(void) {
  for (unsigned i = 0; i < sizeof(s_rom); i++) s_rom[i] = (uint8_t)(i * 7u + (i >> 8));
  hard_assert(romemul_start(s_rom));
}

/* Each check is a firmware: its main(), run from power-on. */
static void (*s_main)(void);
static void app_main(void) { s_main(); }
const mdfw_app_t mdfw_app = {.name = "turns", .version = "v0", .main = app_main};

static void start(void (*fw)(void), const char *options) {
  s_main = fw;
  CHECK(console_on(options) == 0);
}
static void stop(void) { s_plugin->power_off(); }

/* ---- Three watchers in a loop -------------------------------------------- */

static volatile unsigned s_taken;
static void fw_three(void) {
  serve();
  int w[3];
  for (unsigned i = 0; i < 3; i++) w[i] = romemul_watchStart(0x101 + i);
  for (;;) {
    for (int i = 0; i < 3; i++) {
      if (romemul_watchTake(w[i])) s_taken++;
    }
    tight_loop_contents();
  }
}
/* Each wakes the core, the one that it has just taken too. */
static void check_three(const char *options) {
  for (uint16_t at = 0x1101; at < 0x1104; at++) {
    s_taken = 0;
    start(fw_three, options);
    for (unsigned i = 1; i <= 10; i++) {
      console_read(at);
      CHECK(s_taken == i);
      for (int n = 0; n < 5; n++) console_cycle(0x80, 0, 0);
    }
    stop();
  }
}

/* ---- Two cores that try a lock --------------------------------------------- */

static mutex_t s_mutex;
static volatile unsigned s_tries;
static void tries(void) {
  for (;;) {
    if (mutex_try_enter(&s_mutex, NULL)) {
      s_tries++;
      mutex_exit(&s_mutex);
    }
    tight_loop_contents();
  }
}
static void core1_holds(void) {
  sleep_us(500);
  while (!mutex_try_enter(&s_mutex, NULL)) tight_loop_contents();
  sleep_ms(1);
  mutex_exit(&s_mutex);
  tries();
}
static void fw_tries(void) {
  serve();
  mutex_init(&s_mutex);
  mutex_enter_blocking(&s_mutex);
  multicore_launch_core1(core1_holds);
  sleep_ms(1);
  mutex_exit(&s_mutex);
  tries();
}
/* Neither wakes the other for ever: each has failed once. */
static void check_tries(void) {
  start(fw_tries, "");
  while (mdfw_time_us() < 5000) console_cycle(0x80, 0, 0);
  s_tries = 0;
  for (int n = 0; n < 100; n++) console_cycle(0x80, 0, 0);
  CHECK(s_tries && s_tries < 1000);
  stop();
}

/* ---- A loop that follows the bus -------------------------------------- */

static uint32_t s_seen[8], s_pin_reads;
static volatile unsigned s_nseen;

/* It takes an address once two reads agree, and looks at the clock at each
 * round, so it needs two reads of the pins in each cycle. */
static void fw_follow(void) {
  serve();
  uint32_t last = UINT32_MAX, prev = UINT32_MAX;
  const uint32_t from = time_us_32();
  while (s_nseen < 8 && time_us_32() - from < 1000000u) {
    const uint32_t pins = gpio_get_all();
    s_pin_reads++;
    const uint32_t a = pins >> 30 & 1u ? pins >> 6 & 0xFFFu : UINT32_MAX;
    if (a == prev && a != UINT32_MAX && a != last) s_seen[s_nseen++] = last = a;
    prev = a;
  }
}

static void check_follow(const char *options) {
  static const uint16_t bus[] = {0x1FFC, 0x1FFD, 0x1000, 0x1001, 0x0080, 0x1002, 0x1003, 0x1003};
  s_nseen = 0;
  start(fw_follow, options);
  CHECK(s_nseen == 0);
  for (unsigned i = 0; i < 8; i++) CHECK(console_read(bus[i]) == (bus[i] & 0x1000 ? s_rom[bus[i] & 0xFFF] : 0));
  CHECK(s_nseen == 6);
  CHECK(s_seen[0] == 0xFFC && s_seen[1] == 0xFFD && s_seen[2] == 0 && s_seen[3] == 1 &&
        s_seen[4] == 2 && s_seen[5] == 3);
  stop();
}

/* ---- A page written ahead of the 6507 ------------------------------------ */

/* Two regions, each entered through a group of four addresses. When the 6507
 * enters one, the other gets the next segment: here, its number in each byte. */
#define REGION 0x400u
#define SEGMENTS 9u
static uint32_t s_entered[2 * SEGMENTS];
static volatile unsigned s_segment, s_entries, s_no_more;

static void fw_stream(void) {
  serve();
  const int sm[2] = {romemul_hotspotStart(0), romemul_hotspotStart(REGION)};
  memset(s_rom, 0, REGION);
  memset(s_rom + REGION, 1, REGION);
  s_segment = 2;
  s_no_more = romemul_hotspotGroupStart(0x800, 3) < 0 && /* another width */
              romemul_hotspotGroupStart(0x800, 0) < 0 && romemul_hotspotGroupStart(0x800, 8) < 0 &&
              romemul_hotspotStart(0x802) < 0 && romemul_hotspotStart(0x800) == 2 &&
              romemul_hotspotStart(0xC00) == 3 && romemul_hotspotStart(0xE00) < 0;
  for (;;) {
    for (unsigned r = 0; r < 2; r++) {
      if (pio_sm_is_rx_fifo_empty(pio2, (uint)sm[r])) continue;
      s_entered[s_entries++] = pio_sm_get(pio2, (uint)sm[r]);
      if (s_segment < SEGMENTS && s_segment % 2 != r) {
        memset(s_rom + (1 - r) * REGION, (int)s_segment++, REGION);
      }
    }
  }
}

static void check_stream(const char *options) {
  s_entries = 0;
  start(fw_stream, options);
  CHECK(s_no_more);
  for (unsigned seg = 0; seg < SEGMENTS; seg++) {
    const uint16_t at = (uint16_t)(0x1000 + seg % 2 * REGION);
    for (uint16_t i = seg % 4; i < REGION; i += 5) CHECK(console_read(at + i) == seg);
    CHECK(s_entries == seg + 1 && s_entered[seg] == (at & 0xFFFu) + seg % 4);
  }
  /* A stay in the group is one entry, and with A12 low it is left. */
  console_cycle(0x1402, 0, 0);
  console_cycle(0x1403, 0, 0);
  s_bus_cycle += 60;
  console_cycle(0x1400, 0, 0);
  CHECK(s_entries == SEGMENTS + 1 && s_entered[SEGMENTS] == 0x402);
  console_cycle(0x0400, 0, 0);
  CHECK(s_entries == SEGMENTS + 1);
  console_cycle(0x1401, 0, 0);
  CHECK(s_entries == SEGMENTS + 2 && s_entered[SEGMENTS + 1] == 0x401);
  /* The next address is out of it, and with A12 low nothing is in it. */
  console_cycle(0x1404, 0, 0);
  console_cycle(0x0400, 0, 0);
  CHECK(s_entries == SEGMENTS + 2);
  console_cycle(0x1403, 0, 0);
  CHECK(s_entries == SEGMENTS + 3 && s_entered[SEGMENTS + 2] == 0x403);
  stop();
}

/* A FIFO has four; the fifth entry is lost. */
static unsigned s_left;
static void fw_full(void) {
  serve();
  const int sm = romemul_hotspotStart(REGION);
  sleep_ms(1);
  while (!pio_sm_is_rx_fifo_empty(pio2, (uint)sm)) {
    s_entered[s_left++] = pio_sm_get(pio2, (uint)sm);
  }
}

static void check_full(void) {
  s_left = 0;
  start(fw_full, "");
  for (uint16_t i = 0; i < 6; i++) {
    console_cycle((uint16_t)(0x1400 + i % 4), 0, 0);
    console_cycle(0x1000, 0, 0);
  }
  console_until_us(2000);
  CHECK(s_left == 4 && s_entered[0] == 0x400 && s_entered[3] == 0x403);
  stop();
}

/* ---- Bus stuffing -------------------------------------------------------- */

static uint8_t s_bytes[8]; /* s_left: what is left, and in the FIFO */
static volatile unsigned s_order;
static uint32_t s_ended_at;

static void fw_stuff(void) {
  s_no_more = !romemul_stuffStart(); /* not before the engine */
  serve();
  s_no_more = s_no_more && romemul_stuffStart() && !romemul_stuffStart() &&
              romemul_hotspotStart(0) < 0 && !romemul_stuffLeft() && !romemul_stuffFifoLevel();
  for (;;) {
    tight_loop_contents();
    const unsigned done = s_order;
    s_order = 0;
    if (done == 1) romemul_stuffStream(s_bytes, 6);
    if (done == 2) romemul_stuffStream(s_bytes + 6, 2);
    if (done == 3) romemul_stuffWatch(false);
    if (done == 4) romemul_stuffWatch(true);
    if (done == 6) { /* asking for both is no loop */
      s_left = romemul_stuffLeft();
      s_left = s_left * 10u + romemul_stuffFifoLevel();
      romemul_stuffStream(s_bytes + 6, 2);
    }
    if (done == 5) {
      romemul_stuffStream(s_bytes, 6);
      while (romemul_stuffLeft()) tight_loop_contents();
      s_ended_at = (uint32_t)mdfw_cycle();
      while (romemul_stuffFifoLevel()) tight_loop_contents();
      s_ended_at = (uint32_t)mdfw_cycle() - s_ended_at;
    }
  }
}

/* What the TIA gets of a byte that the 6507 writes. */
static uint8_t store(uint16_t addr, uint8_t data) {
  console_read(0x1000);
  const emumd2600_answer_t a = console_cycle(addr, data, 1);
  CHECK(!(a.data & a.drive)); /* it never drives a one */
  return data & (a.data | (uint8_t)~a.drive);
}
static uint8_t low(uint16_t addr) { return console_cycle(addr, 0xFF, 0).drive; }
/* The firmware does it at the end of the next cycle. */
static void soon(unsigned n) {
  s_order = n;
  mdfw_wake_idle();
}
static void order(unsigned n) {
  soon(n);
  console_read(0x1000);
}

static void check_stuff(const char *options) {
  static const uint8_t bytes[8] = {0x00, 0xA5, 0x5A, 0x0F, 0xF0, 0x81, 0x3C, 0xC3};
  memcpy(s_bytes, bytes, sizeof(bytes));
  s_order = 0;
  start(fw_stuff, options);
  CHECK(s_no_more);
  CHECK(store(0x5B, 0xFF) == 0xFF); /* an empty stream */
  order(1);
  s_bytes[3] = 0; /* read ahead; the fifth byte is not */
  s_bytes[4] = 0x77;
  CHECK(store(0x40, 0xFF) == 0x00 && store(0x7F, 0xFF) == 0xA5);
  CHECK((uint8_t)(gpio_get_all64() >> 32) == 0xA5); /* and so do the pins */
  /* Another register, the RAM, the cartridge, and A8-A11, which it does not see. */
  CHECK(store(0x1B, 0xFF) == 0xFF && store(0x80, 0xFF) == 0xFF && store(0xC0, 0xFF) == 0xFF);
  CHECK(console_read(0x1040) == s_rom[0x40]);
  CHECK(store(0x0F5B, 0xF0) == 0x50); /* a zero of the 6507's stays */
  CHECK(store(0x5B, 0xFF) == 0x0F && store(0x5B, 0xFF) == 0x77 && store(0x5B, 0xFF) == 0x81);
  CHECK(store(0x5B, 0xFF) == 0xFF); /* past the end */
  /* From the next one on, whatever was left; a read takes one too. */
  order(1);
  CHECK(store(0x5B, 0xFF) == 0x00);
  order(2);
  console_read(0x1000);
  const emumd2600_answer_t read = console_cycle(0x4C, 0xFF, 0);
  CHECK(read.data == 0 && read.drive == 0xC3);
  /* Held until the cartridge is read; only the first cycle out of it counts. */
  CHECK(console_cycle(0x80, 0xFF, 0).drive == 0xC3 && console_cycle(0x5B, 0xFF, 1).drive == 0xC3);
  CHECK(console_read(0x1001) == s_rom[1]);
  CHECK(console_cycle(0x80, 0xFF, 0).drive == 0 && console_cycle(0x5B, 0xFF, 1).drive == 0);
  CHECK(store(0x5B, 0xFF) == 0xC3);
  /* The watcher off, and on: it goes on from where it was. */
  order(1);
  order(3);
  CHECK(store(0x5B, 0xFF) == 0xFF);
  order(4);
  CHECK(store(0x5B, 0xFF) == 0x00);
  order(1);
  order(3); /* off with A12 high, it looks as soon as it is on */
  soon(4);
  CHECK(low(0x80) == 0 && low(0x5B) == 0xFF);
  console_read(0x1000);
  soon(3); /* off once it has looked, it waits for A12 high first */
  CHECK(low(0x80) == 0);
  console_read(0x1000);
  soon(4);
  CHECK(low(0x80) == 0 && low(0x5B) == 0);
  console_read(0x1000);
  soon(3);
  CHECK(low(0x80) == 0);
  order(4); /* and here it has it at once */
  CHECK(low(0x5B) == 0x5A);
  /* What it holds stays, with the watcher off or another stream. */
  soon(3);
  CHECK(low(0x80) == 0x5A);
  soon(2);
  CHECK(low(0x80) == 0x5A && low(0x80) == 0x5A);
  order(4);
  CHECK(store(0x5B, 0xFF) == 0x3C && store(0x5B, 0xFF) == 0xC3);
  /* A stream that comes after the look is for the next one. */
  console_read(0x1000);
  soon(1);
  CHECK(low(0x5B) == 0 && low(0x5B) == 0);
  order(6);
  CHECK(s_left == 24 && store(0x5B, 0xFF) == 0x3C && store(0x5B, 0xFF) == 0xC3);
  /* A loop that waits for the end of the stream: the FIFO has the last four. */
  order(5);
  for (unsigned i = 0; i < 6; i++) store(0x5B, 0xFF);
  console_read(0x1000);
  CHECK(s_ended_at == 8);
  CHECK(!s_end_code);
  stop();
}

/* A loop round the level alone, or what is left, waits for the first byte, which an
 * alarm gives; a 0 takes no time. The report counts the writes that got one, the one
 * that the firmware reboots on too, and not a read that did. */
static bool s_by_left;
static uint32_t asked(void) { return s_by_left ? romemul_stuffLeft() : romemul_stuffFifoLevel(); }
static uint32_t stuffed_writes(void) {
  for (const emumd2600_variable_t *v = s_plugin->variables; v->name; v++) {
    if (!strcmp(v->name, "mdfw.stuffed_writes")) return *(const volatile uint32_t *)v->at;
  }
  return 99;
}
static int64_t on_stream(alarm_id_t id, void *arg) {
  romemul_stuffStream(s_bytes, 6);
  return 0;
}
static void fw_first(void) {
  s_left = 0;
  serve();
  romemul_stuffStart();
  s_ended_at = (uint32_t)mdfw_cycle();
  for (int i = 0; i < 3; i++) asked();
  s_ended_at = (uint32_t)mdfw_cycle() - s_ended_at;
  add_alarm_in_us(1000, on_stream, NULL, true);
  while (!asked()) {
  }
  s_left = (uint32_t)mdfw_time_us();
  while (romemul_stuffFifoLevel()) {
  }
  watchdog_reboot(0, 0, 0);
  for (;;) tight_loop_contents();
}
static void check_first(const char *options, bool by_left) {
  s_by_left = by_left;
  start(fw_first, options);
  store(0x5B, 0xFF); /* no stream yet */
  while (mdfw_time_us() < 1100) console_read(0x1000);
  CHECK(s_left == 1000 && s_ended_at == 0 && stuffed_writes() == 0);
  for (int i = 0; i < 3; i++) store(0x5B, 0xFF);
  store(0x80, 0xFF); /* the RAM */
  console_read(0x1000);
  low(0x5B); /* a read */
  CHECK(stuffed_writes() == 3);
  for (int i = 0; i < 4; i++) store(0x5B, 0xFF); /* and two are left */
  for (int i = 0; i < 1000000 && s_left; i++) console_read(0x1000); /* it starts again */
  CHECK(stuffed_writes() == 5 && s_left == 0 && !s_end_code);
  stop();
}

/* Not beside a hotspot's watcher; what it took stays taken. */
static void fw_stuff_late(void) {
  serve();
  s_no_more = romemul_hotspotStart(0) == 0 && !romemul_stuffStart() && !romemul_stuffStart() &&
              romemul_hotspotStart(REGION) == 2;
  romemul_stuffStream(s_bytes, 6);
  romemul_stuffWatch(true);
}
static void check_stuff_late(void) {
  s_no_more = false;
  start(fw_stuff_late, "");
  CHECK(s_no_more && store(0x5B, 0xFF) == 0xFF);
  stop();
}

/* ---- A main loop with two watchers and a clock -------------------------- */

static volatile unsigned s_rounds, s_marks, s_other, s_blinks;
static void fw_loop(void) {
  serve();
  const int a = romemul_watchStart(0xE10), b = romemul_watchStart(0xE40);
  absolute_time_t next = make_timeout_time_ms(1);
  for (;;) {
    s_rounds++;
    s_marks += romemul_watchTake(a);
    s_other += romemul_watchTake(b);
    if (time_reached(next)) {
      s_blinks++;
      next = delayed_by_ms(next, 1);
    }
  }
}

static void check_loop(const char *options, bool every_cycle) {
  s_rounds = s_marks = s_other = s_blinks = 0;
  start(fw_loop, options);
  CHECK(s_rounds == 2); /* one whole round finding nothing, then it stops at the next */
  console_cycle(0x80, 0, 0);
  const unsigned before = s_rounds;
  console_cycle(0x1E10, 0, 0); /* seen in its own cycle */
  CHECK(s_marks == 1 && s_other == 0 && s_rounds > before);
  console_cycle(0x1E40, 0, 0);
  CHECK(s_marks == 1 && s_other == 1);
  console_cycle(0x1E11, 0, 0);
  console_cycle(0x0E10, 0, 0); /* not the cartridge's */
  CHECK(s_marks == 1 && s_other == 1);
  /* An address that stays: blind in the next cycle, counted after it. */
  s_bus_cycle += 3;
  console_cycle(0x1E10, 0, 0);
  CHECK(s_marks == 3);
  console_until_us(10000);
  CHECK(s_blinks == 9 || s_blinks == 10);
  const uint64_t at = mdfw_time_us();
  const unsigned rounds = s_rounds;
  console_until_us(at + 1000);
  CHECK(every_cycle ? s_rounds - rounds > 1000 : s_rounds - rounds < 100);
  stop();
}

/* ---- The clock ---------------------------------------------------------- */

static volatile int s_step;
static uint32_t s_took, s_cycles, s_turn_moves;
static uint64_t s_reached;
static void fw_clock(void) {
  serve();
  const uint32_t a = time_us_32();
  volatile unsigned n = 0;
  while (n < 100000) n = n + 1; /* a core takes no time */
  s_turn_moves = time_us_32() - a;
  s_step = 1;
  while (time_us_32() - a < 300u) tight_loop_contents();
  s_took = time_us_32() - a;
  s_step = 2;
  const uint32_t c = m33_hw->dwt_cyccnt;
  while (m33_hw->dwt_cyccnt - c < 15000u) tight_loop_contents(); /* 100 us at 150 MHz */
  s_cycles = m33_hw->dwt_cyccnt - c;
  s_step = 3;
  const absolute_time_t t = make_timeout_time_us(777);
  while (!time_reached(t)) tight_loop_contents();
  s_reached = time_us_64() - t;
  CHECK(timer_hw->timerawl == time_us_32() && timer0_hw->timerawh == 0);
  s_step = 4;
}

/* A variable changes: a core in an idle poll sees it at once, whatever it
 * polled, one in a loop on the clock too, and one that sleeps does not. */
static volatile unsigned s_variable, s_saw;
static void fw_idle_tight(void) {
  serve();
  for (;;) {
    s_saw = s_variable;
    tight_loop_contents();
  }
}
static void fw_idle_clock(void) {
  serve();
  for (;;) {
    s_saw = s_variable;
    (void)time_us_32();
  }
}
static void fw_idle_sleep(void) {
  serve();
  for (;;) {
    s_saw = s_variable;
    sleep_us(500);
  }
}
static void check_wake_idle(void) {
  static void (*const loops[])(void) = {fw_idle_tight, fw_idle_clock, fw_idle_sleep};
  for (int i = 0; i < 3; i++) {
    s_variable = s_saw = 0;
    start(loops[i], "");
    /* Not each time where the loop looks again by itself. */
    for (unsigned n = 1; n <= 20; n++) {
      s_variable = n;
      mdfw_wake_idle();
      console_cycle(0x80, 0, 0);
      CHECK(i == 2 ? s_saw == 0 : s_saw == n);
    }
    stop();
  }
}

static void check_clock(void) {
  s_step = 0;
  start(fw_clock, "");
  CHECK(s_step == 1 && s_turn_moves == 0);
  console_until_us(2000);
  CHECK(s_step == 4);
  CHECK(s_took >= 300 && s_took < 310);
  CHECK(s_cycles >= 15000 && s_cycles < 16500);
  CHECK(s_reached <= 1);
  /* The clock is the 6507's. */
  stop();
  s_bus_cycle = 5000;
  start(fw_clock, "");
  const uint64_t from = mdfw_time_us();
  for (int i = 0; i < 1182298; i++) console_cycle(0x80, 0, 0);
  CHECK(mdfw_time_us() - from == 1000000);
  stop();
}

/* ---- Waits and what ends them ------------------------------------------- */

static semaphore_t s_sem;
static mutex_t s_mutex;
static critical_section_t s_cs;
static volatile int s_got;

static void core1_echo(void) {
  for (;;) multicore_fifo_push_blocking(multicore_fifo_pop_blocking() * 2u + get_core_num());
}
static void fw_fifo(void) {
  serve();
  multicore_launch_core1(core1_echo);
  uint32_t v = 0;
  for (uint32_t i = 1; i <= 100; i++) {
    multicore_fifo_push_blocking(i);
    v += multicore_fifo_pop_blocking() == i * 2u + 1u;
  }
  s_got = (int)v;
  const uint64_t a = time_us_64();
  CHECK(!multicore_fifo_pop_timeout_us(1000, &v));
  s_took = (uint32_t)(time_us_64() - a);
  s_step = 1;
  while (!multicore_fifo_rvalid()) {
    if (s_step == 1) multicore_fifo_push_blocking(20);
    s_step = 2;
  }
  CHECK(multicore_fifo_pop_blocking() == 41);
  s_step = 3;
}

static void core1_locks(void) {
  mutex_enter_blocking(&s_mutex);
  s_got = 1;
  sleep_us(500); /* it waits with the lock */
  s_got = 2;
  mutex_exit(&s_mutex);
  critical_section_enter_blocking(&s_cs);
  sleep_us(100);
  critical_section_exit(&s_cs);
  sleep_us(100);
  sem_release(&s_sem);
}
static void fw_locks(void) {
  serve();
  mutex_init(&s_mutex);
  critical_section_init(&s_cs);
  sem_init(&s_sem, 0, 1);
  multicore_launch_core1(core1_locks);
  while (!s_got) tight_loop_contents(); /* a variable: seen by looking again */
  CHECK(!mutex_try_enter(&s_mutex, NULL));
  mutex_enter_blocking(&s_mutex);
  CHECK(s_got == 2 && time_us_32() < 700u);
  mutex_enter_blocking(&s_mutex); /* recursive, as EmuMD's */
  mutex_exit(&s_mutex);
  mutex_exit(&s_mutex);
  sleep_us(10);
  critical_section_enter_blocking(&s_cs);
  critical_section_exit(&s_cs);
  CHECK(!sem_acquire_timeout_us(&s_sem, 5));
  sem_acquire_blocking(&s_sem);
  s_step = 1;
}

static void core1_sev(void) {
  sleep_us(200);
  s_got = 1;
  __sev();
  for (;;) __wfi();
}
static void fw_wfe(void) {
  serve();
  multicore_launch_core1(core1_sev);
  while (!s_got) __wfe();
  s_took = time_us_32();
  multicore_reset_core1(); /* a join, from a core */
  s_step = 1;
}

static void run_us(uint64_t us) { console_until_us(mdfw_time_us() + us); }

static void check_waits(void) {
  s_step = s_got = 0;
  start(fw_fifo, "");
  CHECK(s_got == 100); /* a hundred round trips in no time */
  run_us(3000);
  CHECK(s_step == 3 && s_took >= 1000 && s_took <= 1001);
  stop();
  s_step = s_got = 0;
  start(fw_locks, "");
  run_us(2000);
  CHECK(s_step == 1);
  stop();
  s_step = s_got = 0;
  start(fw_wfe, "");
  run_us(1500);
  CHECK(s_step == 1 && s_took >= 200 && s_took <= 202);
  stop();
}

/* ---- Power-off with a core inside each kind of wait ---------------------- */

static int s_kind;
static void wait_in(int kind) {
  switch (kind) {
    case 0: sleep_ms(100000); break;
    case 1: multicore_fifo_pop_blocking(); break;
    case 2: for (;;) multicore_fifo_push_blocking(1); break;
    case 3: for (;;) __wfe(); break;
    case 4: for (;;) tight_loop_contents(); break;
    case 5: for (;;) gpio_get_all(); break;
    case 6: for (;;) time_us_32(); break;
    case 7: sem_acquire_blocking(&s_sem); break;
    case 8: (void)sio_hw->gpio_in; break;
    case 9: for (;;) (void)multicore_fifo_rvalid(); break;
    case 10: for (;;) sleep_us(0); break;
    case 11: for (;;) sem_try_acquire(&s_sem); break;
    case 12: watchdog_reboot(0, 0, 0); break;
    case 13: panic("on purpose %d", 7); break;
    default: break; /* it returns */
  }
}
#define KINDS 15
static void core1_wait(void) { wait_in(s_kind); }
static void fw_wait(void) {
  serve();
  sem_init(&s_sem, 0, 1);
  if (s_kind >= KINDS) {
    s_kind -= KINDS;
    multicore_launch_core1(core1_wait);
    for (;;) sleep_ms(1);
  }
  wait_in(s_kind);
}

static void check_power_off(void) {
  for (int kind = 0; kind < 2 * KINDS; kind++) {
    for (int cycles = 0; cycles < 300; cycles += 299) {
      s_kind = kind;
      if (kind % KINDS == 12 && cycles) continue; /* it would reboot for ever */
      start(fw_wait, "");
      for (int i = 0; i < cycles; i++) console_cycle(0x1000, 0, 0);
      stop();
      if (kind % KINDS == 13) {
        CHECK(s_end_code == EMUMD2600_END_FAULT && !strcmp(s_end_why, "panic: on purpose 7"));
      } else {
        CHECK(s_end_code == 0);
      }
    }
  }
}

/* ---- The register loops, reboots, timers --------------------------------- */

static void core1_pins(void) {
  while (sio_hw->gpio_in != 1) s_got++;
  s_got = -1;
}
static void fw_registers(void) {
  serve();
  multicore_launch_core1(core1_pins);
  s_step = 1;
}

static volatile unsigned s_boots;
static uint64_t s_rand[4];
static void fw_reboot(void) {
  serve();
  s_rand[s_boots] = get_rand_64();
  s_boots++;
  if (s_boots < 3) {
    sleep_us(50);
    watchdog_reboot(0, 0, 0);
    s_step = 99; /* never here */
  }
  s_step = (int)s_boots;
  for (;;) sleep_ms(1);
}

static repeating_timer_t s_timer;
static volatile unsigned s_ticks;
static volatile uint32_t s_last_tick;
static bool on_timer(repeating_timer_t *rt) {
  (void)rt;
  s_ticks++;
  s_last_tick = time_us_32();
  sem_release(&s_sem);
  return true;
}
static bool on_bad_timer(repeating_timer_t *rt) {
  (void)rt;
  sleep_ms(1); /* an interrupt cannot */
  return true;
}
static void fw_timer(void) {
  serve();
  sem_init(&s_sem, 0, 1);
  add_repeating_timer_us(-1000, on_timer, NULL, &s_timer);
  for (;;) {
    sem_acquire_blocking(&s_sem);
    s_got++;
    CHECK(time_us_32() == s_last_tick);
  }
}
static void fw_bad_timer(void) {
  serve();
  add_repeating_timer_us(100, on_bad_timer, NULL, &s_timer);
  for (;;) sleep_ms(1);
}

static void check_rest(void) {
  s_got = s_step = 0;
  start(fw_registers, "");
  run_us(500);
  CHECK(s_got == 0 && s_step == 1 && logged("that loop is modelled, not run"));
  stop();

  s_boots = 0;
  start(fw_reboot, "");
  const uint64_t before = s_bus_cycle;
  while (s_step != 3 && s_bus_cycle < before + 100000) console_cycle(0x80, 0, 0);
  CHECK(s_boots == 3 && s_step == 3 && mdfw_time_us() < 20);
  /* Twice 50 us, and 8 ms with nothing served. */
  CHECK(s_bus_cycle - before > 18900 && s_bus_cycle - before < 19100);
  CHECK(s_rand[0] != s_rand[1] && s_rand[1] != s_rand[2]);
  stop();

  s_got = 0;
  s_ticks = 0;
  start(fw_timer, "");
  run_us(5500);
  CHECK(s_ticks == 5 && s_got == 5);
  s_bus_cycle += 70; /* in a WSYNC too */
  for (int i = 0; i < 100; i++, s_bus_cycle += 70) console_cycle(0x80, 0, 0);
  CHECK(s_ticks >= 10 && s_got == (int)s_ticks);
  stop();
  start(fw_bad_timer, "");
  run_us(500);
  CHECK(s_end_code == EMUMD2600_END_FAULT && strstr(s_end_why, "callback waits"));
  stop();
}

/* ---- The bus -------------------------------------------------------------- */

static void fw_serve(void) {
  serve();
  sleep_us(20);
  s_rom[5] = 0xEE;
}

static void check_bus(void) {
  start(fw_serve, "");
  CHECK(console_cycle(0x1123, 0, 0).drive == 0xFF && console_cycle(0x0123, 0, 0).drive == 0);
  CHECK(console_read(0x1005) == 35);
  run_us(30);
  CHECK(console_read(0x1005) == 0xEE); /* the firmware's memory, as it is now */
  CHECK(s_end_code == 0);
  console_cycle(0x1005, 1, 1);
  CHECK(s_end_code == EMUMD2600_END_CONTENTION && strstr(s_end_why, "$F005"));
  stop();
  start(fw_serve, "contention=count");
  console_cycle(0x1005, 1, 1);
  CHECK(s_end_code == 0);
  const emumd2600_variable_t *v = s_plugin->variables;
  CHECK(!strcmp(v[0].name, "mdfw.contentions") && *(const volatile uint64_t *)v[0].at == 1);
  stop();
}

/* ---- Orders and limits --------------------------------------------------- */

static mutex_t s_mutex2;
static volatile int s_flag2;
static int s_which;
static volatile unsigned s_count;

/* A byte changed in the very cycle that reads it: the 6507 has the old one. */
static void fw_change(void) {
  serve();
  s_rom[5] = 0;
  for (uint32_t last = 0;;) {
    const uint32_t a = gpio_get_all() >> 6 & 0xFFFu;
    if (a == 5 && last != 5) s_rom[5]++;
    last = a;
  }
}

/* What core 1 does when the 6507 reads the mark, core 0 sees in that cycle. */
static void core1_wakes(void) {
  const int mark = romemul_watchStart(0xE10);
  if (s_which == 2) mutex_enter_blocking(&s_mutex);
  while (!romemul_watchTake(mark)) tight_loop_contents();
  if (s_which == 0) multicore_fifo_push_blocking(1);
  if (s_which == 1) sem_release(&s_sem);
  if (s_which == 2) mutex_exit(&s_mutex);
  mdfw_wait_forever();
}
static void fw_wakes(void) {
  serve();
  sem_init(&s_sem, 0, 1);
  mutex_init(&s_mutex);
  multicore_launch_core1(core1_wakes);
  sleep_us(5);
  s_step = 1;
  if (s_which == 0) while (!multicore_fifo_rvalid()) {}
  if (s_which == 1) while (!sem_try_acquire(&s_sem)) {}
  if (s_which == 2) while (!mutex_try_enter(&s_mutex, NULL)) {}
  s_step = 2;
}

static void fw_depth(void) {
  serve();
  const int mark = romemul_watchStart(0xE10);
  sleep_us(100);
  s_count = romemul_watchTake(mark);
}

/* It takes the lock again as soon as it frees it. */
static void core1_greedy(void) {
  for (;;) {
    mutex_enter_blocking(&s_mutex2);
    sleep_us(100);
    mutex_exit(&s_mutex2);
  }
}
static void fw_fair(void) {
  serve();
  mutex_init(&s_mutex2);
  multicore_launch_core1(core1_greedy);
  sleep_us(150);
  mutex_enter_blocking(&s_mutex2);
  s_took = time_us_32();
}

static bool on_flag(repeating_timer_t *rt) {
  (void)rt;
  s_flag2 = 1;
  return false;
}
static void fw_interrupt(void) {
  serve();
  add_repeating_timer_us(100, on_flag, NULL, &s_timer);
  while (!s_flag2) {
    if (s_which) __wfi();
    else __wfe();
  }
  s_took = time_us_32();
}

/* An interrupt comes after the critical section, not inside it. */
static volatile bool s_inside;
static bool on_section(repeating_timer_t *rt) {
  (void)rt;
  CHECK(!s_inside);
  critical_section_enter_blocking(&s_cs);
  busy_wait_us(3);
  critical_section_exit(&s_cs);
  s_count++;
  return true;
}
static void fw_section(void) {
  serve();
  critical_section_init(&s_cs);
  add_repeating_timer_us(-100, on_section, NULL, &s_timer);
  for (;;) {
    critical_section_enter_blocking(&s_cs);
    s_inside = true;
    busy_wait_us(5);
    s_inside = false;
    critical_section_exit(&s_cs);
    sleep_us(1);
  }
}

static bool on_clock(repeating_timer_t *rt) {
  (void)rt;
  s_count++;
  const uint32_t from = time_us_32();
  while (time_us_32() - from < 5u) tight_loop_contents();
  return true;
}
static void fw_clock_timer(void) {
  serve();
  add_repeating_timer_us(100, on_clock, NULL, &s_timer);
}

/* Loops that wait for a variable while something else says yes. */
static void core1_flag(void) {
  sleep_ms(1);
  s_flag2 = 1;
}
static void fw_yes(void) {
  serve();
  critical_section_init(&s_cs);
  sem_init(&s_sem, 1, 1);
  multicore_launch_core1(core1_flag);
  const absolute_time_t t = make_timeout_time_us(100);
  while (!s_flag2) {
    if (s_which == 0) {
      critical_section_enter_blocking(&s_cs);
      critical_section_exit(&s_cs);
    } else if (s_which == 1) {
      if (time_reached(t)) s_count = 1;
    } else {
      s_count = (unsigned)sem_available(&s_sem);
    }
  }
  s_step = 1;
}

static void fw_late(void) { /* 1050 round trips, or a long wait, then it serves */
  if (s_which == 0) {
    multicore_launch_core1(core1_echo);
    for (uint32_t i = 0; i < 1050; i++) {
      multicore_fifo_push_blocking(i);
      multicore_fifo_pop_blocking();
    }
  } else {
    sleep_ms(2500);
  }
  serve();
}

static void fw_option(void) {
  serve();
  const char *mode = mdfw_option("mode");
  sleep_us(50);
  s_step = !strcmp(mode, "fast") && gpio_get(40) == gpio_get(41);
}

static void start_which(void (*fw)(void), int which, const char *options) {
  s_which = which;
  s_step = s_flag2 = 0;
  s_count = s_took = 0;
  start(fw, options);
}

static void check_limits(void) {
  start_which(fw_change, 0, "");
  for (int i = 0; i < 4; i++) {
    CHECK(console_read(0x1005) == i);
    console_cycle(0x80, 0, 0);
  }
  stop();
  for (int i = 0; i < 3; i++) {
    start_which(fw_wakes, i, "");
    run_us(200);
    CHECK(s_step == 1);
    console_cycle(0x1E10, 0, 0);
    CHECK(s_step == 2);
    stop();
  }
  start_which(fw_depth, 0, "");
  for (int i = 0; i < 6; i++) {
    console_cycle(0x1E10, 0, 0);
    console_cycle(0x80, 0, 0);
  }
  run_us(200);
  CHECK(s_count == 4);
  stop();
  start_which(fw_fair, 0, "");
  run_us(1000);
  CHECK(s_took >= 200 && s_took < 205);
  stop();
  for (int i = 0; i < 2; i++) {
    start_which(fw_interrupt, i, "");
    run_us(500);
    CHECK(s_took >= 100 && s_took < 103);
    stop();
  }
  start_which(fw_section, 0, "");
  run_us(10050);
  CHECK(s_count >= 98 && s_end_code == 0);
  stop();
  start_which(fw_clock_timer, 0, "");
  run_us(1000);
  CHECK(s_end_code == EMUMD2600_END_FAULT && s_count == 1); /* nothing runs after it */
  stop();
  for (int i = 0; i < 3; i++) {
    start_which(fw_yes, i, "");
    run_us(1500);
    CHECK(s_step == 1);
    stop();
  }
  start_which(fw_late, 0, "");
  CHECK(console_cycle(0x1FFC, 0, 0).drive == 0xFF);
  stop();
  start_which(fw_late, 1, "");
  CHECK(mdfw_time_us() >= 2000000 && console_cycle(0x1FFC, 0, 0).drive == 0);
  run_us(500100);
  CHECK(console_cycle(0x1FFC, 0, 0).drive == 0xFF);
  stop();
  start_which(fw_option, 0, "mode=fast;contention=count");
  console_cycle(0x1000, 1, 1);
  run_us(200);
  CHECK(s_step == 1);
  stop();
}

/* ---- The same every time, and from two threads ------------------------------ */

static uint64_t s_random;
static void core1_mix(void) {
  for (uint32_t i = 0;; i++) {
    s_rom[i & 0xFF] ^= (uint8_t)(time_us_32() + get_rand_32());
    sleep_us(i % 40);
    if (multicore_fifo_wready()) multicore_fifo_push_blocking(i);
  }
}
static void fw_mix(void) {
  serve();
  multicore_launch_core1(core1_mix);
  for (;;) {
    uint32_t v;
    if (multicore_fifo_pop_timeout_us(15, &v)) s_rom[v & 0xFF] += (uint8_t)(gpio_get_all() >> 6);
    s_random = get_rand_64();
  }
}

static uint64_t served(void) {
  for (const emumd2600_variable_t *v = s_plugin->variables; v->name; v++) {
    if (!strcmp(v->name, "mdfw.served")) return *(const volatile uint64_t *)v->at;
  }
  return 0;
}

static void *run_mix(void *arg) {
  (void)arg;
  for (unsigned i = 0; i < 20000; i++) {
    if (i % 23 == 0) s_bus_cycle += i % 70;
    console_cycle((uint16_t)(0x1000 | (i * 13u & 0xFFu)), 0, 0);
  }
  return NULL;
}

static uint64_t mix(bool threads) {
  s_bus_cycle = 0;
  start(fw_mix, "");
  if (threads) { /* power_on on one, the cycles on another, as with a window */
    pthread_t t;
    pthread_create(&t, NULL, run_mix, NULL);
    pthread_join(t, NULL);
  } else {
    run_mix(NULL);
  }
  const uint64_t hash = served();
  stop();
  return hash;
}

static void check_repeats(void) {
  const uint64_t a = mix(false), random = s_random;
  CHECK(a != 0);
  CHECK(mix(false) == a && s_random == random);
  CHECK(mix(true) == a);
  s_console.seed = 2;
  CHECK(mix(false) != a);
  s_console.seed = 1;
}

/* ---- A core with no way out: 10 s of real time -------------------------------- */

static volatile bool s_flag;
static void fw_stuck(void) {
  serve();
  sleep_us(10);
  while (!s_flag) {
    s_rounds++;
    if (s_which) printf("."); /* it has printf's lock most of the time */
  }
}

int main(int argc, char **argv) {
  if (argc > 1) { /* stuck, or printing */
    s_which = !strcmp(argv[1], "printing");
    if (s_which) setvbuf(stdout, NULL, _IONBF, 0);
    if (s_which && !freopen("/dev/null", "w", stdout)) return 1;
    start(fw_stuck, "");
    run_us(50);
    CHECK(s_end_code == EMUMD2600_END_FAULT && strstr(s_end_why, "core 0 is in a loop"));
    const unsigned rounds = s_rounds; /* its thread is gone */
    struct timespec ts = {0, 50000000};
    nanosleep(&ts, NULL);
    CHECK(s_rounds == rounds);
    stop();
    fprintf(stderr, "turns_test %s: %s\n", argv[1], s_fails ? "FAIL" : "OK");
    return s_fails ? 1 : 0;
  }
  check_three("");
  check_three("every_cycle=1");
  check_tries();
  check_follow("");
  check_follow("every_cycle=1");
  check_loop("", false);
  check_loop("every_cycle=1", true);
  check_stream("");
  check_stream("every_cycle=1");
  check_full();
  check_stuff("");
  check_stuff("every_cycle=1");
  check_stuff_late();
  for (int left = 0; left < 2; left++) {
    check_first("", left);
    check_first("every_cycle=1", left);
  }
  check_wake_idle();
  check_clock();
  check_waits();
  check_power_off();
  check_rest();
  check_bus();
  check_limits();
  check_repeats();
  return test_result("turns_test");
}
