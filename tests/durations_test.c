/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: durations_test.c
 * Description: The board's declared time (runtime/durations.h), one rule at a
 *              time. Each check is a firmware, run with its cores woken when
 *              something happens and then at every cycle: the same results.
 */
#include "console.h"

#include "banks.h"
#include "channel.h"
#include "engine.h"
#include "hardware/flash.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "romemul.h"
#include "runtime.h"

extern int romemul_watchStart(uint32_t addr);
extern uint32_t romemul_watchTake(int watch);
extern int romemul_hotspotGroupStart(uint32_t first, uint32_t bits);
extern void romemul_stop(void);

#define E(byte) ((RomemulEntry)(0xFF00u | (uint8_t)(byte)))
static RomemulEntry s_rom[8][4096] __attribute__((aligned(8192)));

static void (*s_main)(void) MDFW_KEEP; /* a reboot starts the same one */
static void app_main(void) { s_main(); }
const mdfw_app_t mdfw_app = {.name = "durations", .version = "v0", .main = app_main};

static const char *s_every; /* added to each run's options */
static void start(void (*fw)(void), const char *options) {
  static char all[200];
  snprintf(all, sizeof(all), "%s%s", options, s_every);
  s_main = fw;
  for (int b = 0; b < 8; b++) {
    for (int i = 0; i < 4096; i++) s_rom[b][i] = E(b);
  }
  CHECK(console_on(all) == 0);
}
static void stop(void) { s_plugin->power_off(); }
static void pass(unsigned cycles) {
  while (cycles--) console_cycle(0x80, 0, 0);
}
static uint64_t in_cycles(uint64_t us) { return us * 1182298u / 1000000u; }
/* Reads until it is `byte`: the cycles it took, this one's included. */
static unsigned until(uint16_t addr, uint8_t byte) {
  unsigned n = 1;
  while (console_read(addr) != byte && n < 200000) n++;
  return n;
}

/* ---- A work ------------------------------------------------------------- */

static volatile unsigned s_asked, s_core1;
static volatile unsigned s_told MDFW_KEEP;

/* $100: a page of 16 bytes and a token. $101: it writes nothing served. */
static void fw_page(void) {
  romemul_start(s_rom[0]);
  const int page = romemul_watchStart(0x100), quiet = romemul_watchStart(0x101);
  s_asked = s_told = 0;
  for (;;) {
    if (romemul_watchTake(page)) {
      s_asked++;
      for (int i = 0; i < 16; i++) s_rom[0][0x200 + i] = E(0x10 * s_asked + i);
      s_rom[0][0x300] = E(s_asked);
    }
    if (romemul_watchTake(quiet)) s_told++;
    tight_loop_contents();
  }
}

static void check_work(void) {
  start(fw_page, "time=1");
  CHECK(logged("declared, not measured: a work 330 us, a page work 80 us, a boot 8000 us"));
  /* One byte, polled: the old one until the end, and then all of them. */
  console_read(0x1100);
  CHECK(until(0x1300, 1) == in_cycles(330));
  for (int i = 0; i < 16; i++) CHECK(console_read((uint16_t)(0x1200 + i)) == 0x10 + i);
  /* What it does with nothing served takes no time. */
  console_read(0x1101);
  CHECK(s_told == 1);
  console_read(0x80);
  /* One that comes during a work waits for its end, and takes its own time. */
  console_read(0x1100);
  pass(10);
  console_read(0x1100);
  console_read(0x1101);
  CHECK(s_asked == 2 && s_told == 1);
  CHECK(until(0x1300, 2) == in_cycles(330) - 12);
  CHECK(s_asked == 3 && s_told == 2);
  CHECK(until(0x1300, 3) == in_cycles(330));
  CHECK(!s_end_code);
  stop();

  static const char *slow[] = {"time=1;time.work=100;time.slow=3", "time=1;time.work=0200;time.slow=1.5"};
  for (int i = 0; i < 2; i++) {
    start(fw_page, slow[i]);
    console_read(0x1100);
    CHECK(until(0x1300, 1) == in_cycles(300));
    stop();
  }
  /* No time at all is as with no [time]. */
  static const char *none[] = {"", "time=0", "time=1;time.work=0"};
  for (int i = 0; i < 3; i++) {
    start(fw_page, none[i]);
    console_read(0x1100);
    CHECK(console_read(0x1200) == 0x10 && console_read(0x1201) == 0x11 && console_read(0x1300) == 1);
    CHECK(!s_end_code);
    stop();
  }
}

static void check_race(void) {
  start(fw_page, "time=1");
  console_read(0x1100);
  pass(40);
  CHECK(console_read(0x1205) == 0);
  CHECK(console_read(0x1205) == 0 && console_read(0x1210) == 0 && !s_end_code); /* $210: not written */
  console_cycle(0x0206, 0, 0); /* A12 low */
  console_cycle(0x1206, 0, 1); /* the 6507 writes: another fault */
  CHECK(s_end_code == EMUMD2600_END_CONTENTION);
  stop();

  start(fw_page, "time=1");
  console_read(0x1100);
  pass(40);
  console_read(0x1205);
  CHECK(!s_end_code);
  console_read(0x1300);
  CHECK(s_end_code == EMUMD2600_END_FAULT);
  CHECK(strstr(s_end_why, "read $F205 and $F300 while core 0 was writing them: a work of 17 bytes "
                          "that began 35 us before") != NULL);
  stop();

  /* One byte of each of two works. */
  start(fw_page, "time=1");
  for (int i = 0; i < 2; i++) {
    console_read(0x1100);
    console_read((uint16_t)(0x1205 + i));
    pass(400);
  }
  CHECK(!s_end_code);
  /* A WSYNC that begins during a work and ends after it: the new byte. */
  console_read(0x1100);
  console_read(0x1205);
  s_bus_cycle += 400;
  CHECK(console_read(0x1206) == 0x36 && !s_end_code);
  /* And one that ends during it. */
  console_read(0x1100);
  console_read(0x1205);
  s_bus_cycle += 100;
  console_read(0x1206);
  CHECK(s_end_code == EMUMD2600_END_FAULT);
  stop();
}

/* A second banks_start() in the middle of a work, and a stop and a start: what
 * is written is as late as before. */
static const BankScheme F4;
static void fw_twice(void) {
  romemul_start(s_rom[0]);
  banks_start(s_rom, &F4);
  const int page = romemul_watchStart(0x100), stop_it = romemul_watchStart(0x101);
  for (;;) {
    if (romemul_watchTake(page)) {
      for (int b = 0; b < 8; b++) s_rom[b][0x200] = s_rom[b][0x201] = E(0xA0 + b);
      if (s_told) banks_start(s_rom, &F4);
    }
    if (romemul_watchTake(stop_it)) {
      romemul_stop();
      romemul_start(s_rom[0]);
    }
    tight_loop_contents();
  }
}
static void check_twice(void) {
  for (int again = 0; again < 2; again++) {
    s_told = (unsigned)again;
    start(fw_twice, "time=1");
    if (!again) {
      console_read(0x1101);
      console_cycle(0x1FF6, 0, 0);
    }
    console_read(0x1100);
    CHECK(until(0x1200, again ? 0xA0 : 0xA2) == in_cycles(330));
    CHECK(console_read(0x1201) == (again ? 0xA1 : 0xA3) - 1 && !s_end_code);
    stop();
  }
}

/* Two things that come during a work are found in the same order wherever the
 * core was waiting before it. */
static volatile unsigned s_order;
static void fw_order(void) {
  romemul_start(s_rom[0]);
  const int a = romemul_watchStart(0x100), work = romemul_watchStart(0x101), b = romemul_watchStart(0x102);
  s_order = 1;
  for (;;) {
    if (romemul_watchTake(a)) s_order *= 2;
    if (romemul_watchTake(work)) s_rom[0][0x200] = E(1);
    if (romemul_watchTake(b)) s_order += 1;
    tight_loop_contents();
  }
}
static void check_order(void) {
  for (unsigned wait = 0; wait < 130; wait += 13) {
    start(fw_order, "time=1");
    pass(wait);
    console_read(0x1101);
    pass(20);
    console_read(0x1100);
    console_read(0x80);
    console_read(0x1102);
    pass(900);
    CHECK(s_order == 4);
    stop();
  }
}

/* What it writes once it serves, and what a stop and a new start leave. */
static void fw_after(void) {
  s_rom[0][0x10] = E(0x77);
  romemul_start(s_rom[0]);
  s_rom[0][0x11] = E(0x78);
  const int again = romemul_watchStart(0x100);
  while (!romemul_watchTake(again)) tight_loop_contents();
  s_rom[0][0x12] = E(0x79);
  romemul_stop();
  romemul_start(s_rom[0]);
  for (;;) tight_loop_contents();
}
static void check_after(void) {
  start(fw_after, "time=1");
  /* There is time before the console reads. */
  CHECK(console_read(0x1010) == 0x77 && console_read(0x1011) == 0x78);
  console_read(0x1100);
  CHECK(console_read(0x1012) == 0x79);
  stop();
}

/* ---- Two cores, and an interrupt -------------------------------------------- */

static void core1_counts(void) {
  const int w = romemul_watchStart(0x102);
  for (;;) {
    if (romemul_watchTake(w)) {
      s_core1++;
      if (s_core1 == 3) s_rom[0][0x400] = E(0x99);
      if (s_core1 == 3) s_rom[0][0x401] = E(0x9A);
    }
    tight_loop_contents();
  }
}
static void fw_both(void) {
  s_core1 = 0;
  multicore_launch_core1(core1_counts);
  fw_page();
}
static void check_cores(void) {
  start(fw_both, "time=1");
  console_read(0x1100);
  pass(5);
  console_read(0x1102); /* core 0 is busy */
  CHECK(s_core1 == 1);
  pass(5);
  console_read(0x1102);
  CHECK(s_core1 == 2);
  pass(5);
  console_read(0x1102); /* a work of its own, while core 0's goes on */
  CHECK(s_core1 == 3);
  console_read(0x1205);
  console_read(0x1400); /* a byte of each: no race */
  CHECK(!s_end_code);
  console_read(0x1401);
  CHECK(s_end_code == EMUMD2600_END_FAULT && strstr(s_end_why, "core 1") != NULL);
  stop();
}

static int64_t on_alarm(alarm_id_t id, void *arg) {
  s_rom[0][0x500] = E(0x55);
  return 0;
}
static void fw_alarm(void) {
  add_alarm_in_us(20000, on_alarm, NULL, true);
  fw_page();
}
/* The same byte twice, 100 us apart; and then core 0 starts the banks again. */
static int64_t on_two(alarm_id_t id, void *arg) {
  const bool first = s_rom[0][0x500] == E(0);
  s_rom[0][0x500] = E(first ? 0x56 : 0x57);
  return first ? 100 : 0;
}
static void fw_two(void) {
  romemul_start(s_rom[0]);
  banks_start(s_rom, &F4);
  add_alarm_in_us(20000, on_two, NULL, true);
  sleep_us(20200);
  if (s_told) banks_start(s_rom, &F4);
  for (;;) tight_loop_contents();
}
static void check_two(void) {
  for (int again = 0; again < 2; again++) {
    s_told = (unsigned)again;
    start(fw_two, "time=1");
    console_until_us(20320);
    CHECK(console_read(0x1500) == 0);
    console_until_us(20340);
    CHECK(console_read(0x1500) == 0x56);
    console_until_us(20420);
    CHECK(console_read(0x1500) == 0x56);
    console_until_us(20440);
    CHECK(console_read(0x1500) == 0x57 && !s_end_code);
    stop();
  }
}

static bool on_often(repeating_timer_t *timer) {
  s_rom[0][0x500] = E(s_rom[0][0x500] + 1);
  return true;
}
static void fw_often(void) {
  static repeating_timer_t timer;
  add_repeating_timer_us(-100, on_often, NULL, &timer);
  fw_page();
}

/* Core 1 is reset in the middle of a work, and another program starts there. */
static void core1_again(void) {
  s_rom[0][0x600] = E(0x66);
  for (;;) tight_loop_contents();
}
static void core1_first(void) {
  const int w = romemul_watchStart(0x103);
  while (!romemul_watchTake(w)) tight_loop_contents();
  s_rom[0][0x601] = E(0x67);
  for (;;) tight_loop_contents();
}
static void fw_again(void) {
  romemul_start(s_rom[0]);
  multicore_launch_core1(core1_first);
  const int w = romemul_watchStart(0x104);
  while (!romemul_watchTake(w)) tight_loop_contents();
  multicore_reset_core1();
  multicore_launch_core1(core1_again);
  for (;;) tight_loop_contents();
}
static void check_core1_again(void) {
  start(fw_again, "time=1");
  console_read(0x1103);
  pass(100);
  console_read(0x1104);
  console_read(0x1601);
  CHECK(until(0x1600, 0x66) == in_cycles(330) - 1 && !s_end_code);
  stop();
}

static void check_interrupt(void) {
  /* A work of its own, in the middle of one of core 0's: a byte of each. */
  start(fw_alarm, "time=1");
  console_until_us(19900);
  console_read(0x1100);
  console_read(0x1205);
  console_until_us(20100);
  CHECK(console_read(0x1500) == 0 && !s_end_code);
  const unsigned n = until(0x1300, 1); /* as late as without it */
  CHECK(n > 100 && n < 200 && s_end_code == EMUMD2600_END_FAULT); /* two of core 0's */
  stop();
  /* Core 0 goes on. */
  start(fw_alarm, "time=1");
  console_until_us(20100);
  console_read(0x1101);
  CHECK(s_told == 1 && console_read(0x1500) == 0);
  stop();
  start(fw_alarm, "time=1");
  console_until_us(20000);
  CHECK(until(0x1500, 0x55) == in_cycles(330));
  stop();
  /* One that comes more often than a work takes: each lands in its time. */
  start(fw_often, "time=1");
  console_until_us(20000);
  unsigned changes = 0;
  for (uint8_t last = console_read(0x1500); mdfw_time_us() < 30000;) {
    const uint8_t now = console_read(0x1500);
    changes += now != last;
    last = now;
  }
  CHECK(changes >= 99 && changes <= 101 && !s_end_code);
  stop();
}

/* ---- Banks ---------------------------------------------------------------- */

static const BankScheme F4 = {.name = "F4", .banks = 8, .first = 0xFF4, .groupBits = 2, .groups = 2};
static const BankScheme SC = {.name = "F8SC", .banks = 2, .first = 0xFF8, .groupBits = 1,
                              .groups = 1, .ramSize = 128, .ramRead = 0x80};
static const BankScheme *s_scheme;
static bool s_empty, s_waits;
static volatile bool s_reset;
static void page_work(void) {
  if (s_empty) return;
  if (s_waits) {
    s_rom[0][0x802] = E(0x33);
    sleep_us(s_reset ? 500 : 20);
    s_rom[0][0x803] = E(0x34);
  }
  for (int b = 0; b < 8; b++) s_rom[b][0x800] = s_rom[b][0x801] = E(0x80 + vcsromPageWork.calls);
}
static void fw_banks(void) {
  s_told = 0;
  romemul_start(s_rom[0]);
  banks_start(s_rom, s_scheme);
  banks_setPageWork(page_work);
  const int page = romemul_watchStart(0x100);
  uint32_t taken = channel_count;
  for (;;) {
    if (romemul_watchTake(page)) {
      for (int b = 0; b < 8; b++) s_rom[b][0x200] = s_rom[b][0x201] = E(0xA0 + b);
    }
    while (taken != channel_count) {
      const uint8_t byte = (uint8_t)channel_bytes[taken++ % 256u];
      for (int b = 0; b < 8; b++) s_rom[b][0xC00] = E(byte + 1);
      s_told++;
    }
    if (s_reset && mdfw_banks_working()) {
      multicore_reset_core1();
      s_reset = false;
    }
    tight_loop_contents();
  }
}
static void start_banks(const BankScheme *scheme, const char *options) {
  s_scheme = scheme;
  memset((void *)&vcsromBanks, 0, sizeof(vcsromBanks));
  memset((void *)&vcsromPageWork, 0, sizeof(vcsromPageWork));
  start(fw_banks, options);
}

static void check_banks(void) {
  /* A switch takes no time, and the bank it goes to is in flight too. */
  start_banks(&F4, "time=1");
  console_read(0x1100);
  console_cycle(0x1FF6, 0, 0);
  CHECK(console_read(0x1000) == 2 && console_read(0x1200) == 2 && !s_end_code);
  CHECK(until(0x1200, 0xA2) == in_cycles(330) - 3);
  CHECK(console_read(0x1201) == 0xA2 && !s_end_code);
  /* The same address in two banks is two bytes. */
  for (int b = 0; b < 8; b++) CHECK(s_rom[b][0x200] == E(0xA0 + b));
  stop();
  start_banks(&F4, "time=1");
  console_read(0x1100);
  console_read(0x1200);
  console_cycle(0x1FF6, 0, 0);
  CHECK(!s_end_code);
  console_read(0x1200);
  CHECK(s_end_code == EMUMD2600_END_FAULT);
  stop();
}

static void fw_ram(void) {
  for (int b = 0; b < 2; b++) {
    for (int i = 0; i < 0x80; i++) s_rom[b][i] = 0; /* not driven */
  }
  romemul_start(s_rom[0]);
  banks_start(s_rom, &SC);
  const int page = romemul_watchStart(0x100);
  for (;;) {
    if (romemul_watchTake(page)) s_rom[0][0x85] = E(0x11);
    tight_loop_contents();
  }
}
static void check_ram(void) {
  start(fw_ram, "time=1");
  console_cycle(0x1005, 0x3C, 1);
  CHECK(console_read(0x1085) == 0x3C);
  console_cycle(0x1006, 0x3D, 1);
  CHECK(console_read(0x1086) == 0x3D && console_read(0x1085) == 0x3C && !s_end_code);
  /* Over what a work has in flight. */
  console_read(0x1100);
  console_cycle(0x1005, 0x44, 1);
  CHECK(console_read(0x1085) == 0x44);
  pass(400);
  CHECK(console_read(0x1085) == 0x44 && !s_end_code);
  stop();
}

static void check_page_work(void) {
  start_banks(&F4, "time=1");
  console_cycle(0x1FF5, 0, 0);
  pass(1);
  console_cycle(0x1FF4, 0, 0);
  CHECK(console_read(0x1000) == 0 && vcsromPageWork.calls == 0); /* served first */
  CHECK(console_read(0x1800) == 0);
  console_cycle(0x1D01, 0, 0); /* a byte that core 1 does not hear */
  console_cycle(0x1FF7, 0, 0); /* and a switch that waits */
  CHECK(console_read(0x1000) == 0);
  pass((unsigned)in_cycles(80) - 6);
  CHECK(console_read(0x1000) == 3 && vcsromPageWork.late == 1 && vcsromPageWork.calls == 1);
  CHECK(console_read(0x1800) == 0x80 && console_read(0x1801) == 0x80 && !s_end_code);
  /* 80 us of a 150 MHz clock, to a cycle of the 6507's. */
  CHECK(vcsromPageWork.maxCycles > 11800 && vcsromPageWork.maxCycles <= 12000);
  CHECK(s_told == 0);
  console_cycle(0x1D02, 0, 0);
  pass(400);
  CHECK(s_told == 1 && console_read(0x1C00) == 3);
  stop();
  /* One that waits 20 us in the middle, and one that does nothing. */
  for (int i = 0; i < 2; i++) {
    s_waits = i == 0;
    s_empty = i == 1;
    start_banks(&F4, "time=1");
    console_cycle(0x1FF5, 0, 0);
    pass(1);
    console_cycle(0x1FF4, 0, 0);
    pass((unsigned)in_cycles(s_waits ? 80 + 20 : 80) - 2); /* a sleep ends within a cycle of its time */
    CHECK(vcsromPageWork.calls == 0 && mdfw_banks_working());
    pass(2);
    CHECK(vcsromPageWork.calls == 1);
    CHECK(console_read(0x1802) == (s_waits ? 0x33 : 0) && console_read(0x1800) == (s_waits ? 0x80 : 0));
    CHECK(!s_end_code);
    stop();
  }
  /* Core 1 reset in the middle of one: what it wrote lands all the same. */
  s_waits = true;
  s_empty = false;
  start_banks(&F4, "time=1");
  console_cycle(0x1FF5, 0, 0);
  pass(1);
  s_reset = true;
  console_cycle(0x1FF4, 0, 0);
  pass(200);
  CHECK(!s_reset && vcsromPageWork.calls == 0 && console_read(0x1802) == 0x33);
  CHECK(!mdfw_banks_working());
  stop();
  s_waits = s_empty = false;
  /* It is half written too. */
  start_banks(&F4, "time=1");
  console_cycle(0x1FF5, 0, 0);
  pass(1);
  console_cycle(0x1FF4, 0, 0);
  console_read(0x1800);
  console_read(0x1801);
  CHECK(s_end_code == EMUMD2600_END_FAULT && strstr(s_end_why, "core 1") != NULL);
  stop();
}

/* ---- What a second review found --------------------------------------------- */

static volatile unsigned s_case;
static void one_byte(void) { s_rom[0][0x200] = E(0xB0 + ++s_told); }
static void fw_newer(void) {
  s_told = 0;
  romemul_start(s_rom[0]);
  banks_start(s_rom, &F4);
  banks_setPageWork(one_byte);
  const int w = romemul_watchStart(0x100);
  for (;;) {
    if (romemul_watchTake(w)) s_rom[0][0x200] = E(0xAA);
    tight_loop_contents();
  }
}
/* A long work's byte does not land over what a later and shorter one left there. */
static void check_newer(void) {
  start(fw_newer, "time=1");
  console_read(0x1100);
  uint8_t last = 0; /* and then B1 and B2 */
  for (int i = 0; i < 700; i++) {
    if (i == 10 || i == 330) {
      console_cycle(0x1FF5, 0, 0);
      pass(1);
      console_cycle(0x1FF4, 0, 0);
    }
    const uint8_t now = console_read(0x1200);
    CHECK(now >= last);
    last = now;
  }
  CHECK(last == 0xB2 && !s_end_code);
  stop();
}

/* Banks, one of them alone, and the banks again: what was written between is there. */
static void fw_between(void) {
  romemul_start(s_rom[0]);
  banks_start(s_rom, &F4);
  sleep_ms(1);
  romemul_stop();
  romemul_start(s_rom[0]);
  s_rom[0][0x300] = E(0x55);
  s_rom[0][0x301] = E(0x56);
  sleep_ms(1);
  banks_start(s_rom, &F4);
  for (;;) tight_loop_contents();
}
static void check_between(void) {
  start(fw_between, "time=1");
  console_until_us(40000);
  CHECK(console_read(0x1300) == 0x55 && console_read(0x1301) == 0x56 && !s_end_code);
  stop();
}

/* Other banks, which have the last half of these: the first half is served until
 * a switch, and what is written there is as late as before. */
static const BankScheme F8 = {.name = "F8", .banks = 2, .first = 0xFF8, .groupBits = 1, .groups = 1};
static int64_t on_first(alarm_id_t id, void *arg) {
  s_rom[0][0x200] = E(0x55);
  return 0;
}
static void fw_half(void) {
  romemul_start(s_rom[0]);
  banks_start(s_rom, &F8);
  add_alarm_in_us(20000, on_first, NULL, true);
  sleep_us(19900);
  banks_start(s_rom[1], &F8);
  for (;;) tight_loop_contents();
}
static void check_half(void) {
  start(fw_half, "time=1");
  console_until_us(20000);
  CHECK(until(0x1200, 0x55) == in_cycles(330) && !s_end_code);
  stop();
}

/* An alarm's work in flight: core 0 starts the ROM again (1), and it is as late as
 * before. It writes a byte of core 0's work over (2): that page is half written
 * all the same. */
static int64_t on_page(alarm_id_t id, void *arg) {
  s_rom[0][0x200] = E(0x55);
  return 0;
}
static void fw_beside(void) {
  romemul_start(s_rom[0]);
  add_alarm_in_us(20000, on_page, NULL, true);
  sleep_us(s_case == 2 ? 19900 : 20020);
  if (s_case == 1) {
    romemul_stop();
    romemul_start(s_rom[0]);
  }
  if (s_case == 2) s_rom[0][0x200] = s_rom[0][0x201] = E(0x44);
  for (;;) tight_loop_contents();
}
static void check_beside(void) {
  for (s_case = 0; s_case < 2; s_case++) {
    start(fw_beside, "time=1");
    console_until_us(20000);
    CHECK(until(0x1200, 0x55) == in_cycles(330));
    stop();
  }
  start(fw_beside, "time=1");
  console_until_us(20050);
  console_read(0x1200);
  CHECK(!s_end_code);
  console_read(0x1201);
  CHECK(s_end_code == EMUMD2600_END_FAULT);
  stop();
}

/* A sleep, a flash write and a wait with a limit begin when the work before them
 * is over. */
static void fw_then(void) {
  romemul_start(s_rom[0]);
  const int w = romemul_watchStart(0x100);
  while (!romemul_watchTake(w)) tight_loop_contents();
  s_rom[0][0x200] = E(0x11);
  if (s_case == 1) {
    static const uint8_t page[FLASH_PAGE_SIZE];
    flash_range_program(0x300000, page, sizeof(page));
  } else {
    uint32_t word;
    if (s_case == 0) sleep_us(496);
    else multicore_fifo_pop_timeout_us(496, &word);
  }
  s_rom[0][0x200] = E(0x12);
  for (;;) tight_loop_contents();
}
static void check_then(void) {
  for (s_case = 0; s_case < 3; s_case++) {
    start(fw_then, "time=1");
    console_read(0x1100);
    CHECK(until(0x1200, 0x11) == in_cycles(330));
    const unsigned n = until(0x1200, 0x12);
    CHECK(n >= in_cycles(496 + 330) && n <= in_cycles(496 + 330) + 2);
    stop();
  }
}

/* A report that is looked at, and left there until something else comes. */
static void fw_looks(void) {
  s_told = 0;
  const int sm = romemul_hotspotGroupStart(0x700, 2);
  romemul_start(s_rom[0]);
  const int w = romemul_watchStart(0x100);
  for (;;) {
    if (!pio_sm_is_rx_fifo_empty(pio2, (uint)sm) && s_told) {
      pio_sm_get(pio2, (uint)sm);
      s_told += 100;
    }
    if (romemul_watchTake(w)) s_told++;
    tight_loop_contents();
  }
}
static void check_looks(void) {
  start(fw_looks, "time=1");
  console_read(0x1700);
  pass(100);
  console_read(0x1100);
  pass(100);
  CHECK(s_told == 101 && !s_end_code);
  stop();
}

/* The ROM stops in a cycle of a WSYNC: a later work owes nothing to it. */
static int64_t on_stop(alarm_id_t id, void *arg) {
  romemul_stop();
  return 0;
}
static int64_t on_start(alarm_id_t id, void *arg) {
  romemul_start(s_rom[0]);
  return 0;
}
static void fw_stops(void) {
  add_alarm_in_us(20000, on_stop, NULL, true);
  add_alarm_in_us(20400, on_start, NULL, true);
  fw_page();
}
static void check_stops(void) {
  start(fw_stops, "time=1");
  console_until_us(19800);
  console_read(0x1100);
  s_bus_cycle += in_cycles(400);
  console_read(0x1200);
  console_until_us(20500);
  console_read(0x1100);
  console_read(0x1201);
  CHECK(!s_end_code);
  stop();
}

/* ---- A start ---------------------------------------------------------------- */

static uint32_t s_wait_us MDFW_KEEP;
static void fw_late(void) {
  sleep_us(s_wait_us);
  s_rom[0][1] = E(1); /* a reboot clears it */
  romemul_start(s_rom[0]);
  const int again = romemul_watchStart(0x100);
  while (!romemul_watchTake(again)) tight_loop_contents();
  watchdog_reboot(0, 0, 0);
  for (;;) tight_loop_contents();
}
static void check_start(void) {
  static const struct {
    uint32_t us;
    const char *options;
    int code;
  } starts[] = {{14600, "time=1", 0}, {14800, "time=1", EMUMD2600_END_FAULT}, {14800, "", 0},
                {600, "time=1;time.boot=22000", 0},
                {800, "time=1;time.boot=22000", EMUMD2600_END_FAULT},
                {0, "time=1;time.boot=30000", EMUMD2600_END_FAULT}};
  for (unsigned i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
    s_wait_us = starts[i].us;
    start(fw_late, starts[i].options);
    CHECK(s_end_code == starts[i].code);
    if (s_end_code) CHECK(strstr(s_end_why, "does not serve yet when a cold console") != NULL);
    stop();
  }
  s_wait_us = 0;
  static const struct {
    const char *options;
    uint64_t us;
  } boots[] = {{"", 8000}, {"time=1", 8000}, {"time=1;time.boot=3000", 3000}};
  for (int i = 0; i < 3; i++) {
    start(fw_late, boots[i].options);
    console_read(0x1100);
    const unsigned dark = until(0x1001, 1);
    CHECK(dark == in_cycles(boots[i].us) + 2); /* it serves from the cycle after */
    stop();
  }
}

/* ---- The flash -------------------------------------------------------------- */

static volatile bool s_done;
static uint32_t s_erase, s_program;
static void fw_flash(void) {
  static const uint8_t page[FLASH_SECTOR_SIZE];
  romemul_start(s_rom[0]);
  const int go = romemul_watchStart(0x100);
  s_done = false;
  while (!romemul_watchTake(go)) tight_loop_contents();
  const uint32_t irqs = save_and_disable_interrupts();
  if (s_erase) flash_range_erase(0x100000, s_erase);
  if (s_program) flash_range_program(0x100000, page, s_program);
  restore_interrupts(irqs);
  s_done = true;
  for (;;) tight_loop_contents();
}
static void check_flash(void) {
  static const struct {
    uint32_t erase, program;
    const char *options;
    uint32_t us;
  } writes[] = {{4096, 4096, "time=1", 56200 + 16 * 496}, {4096, 0, "time=1;time.slow=2", 112400},
                {65536 + 8192, 0, "time=1", 238000 + 2 * 56200}, {4096, 4096, "", 0}};
  for (unsigned i = 0; i < sizeof(writes) / sizeof(writes[0]); i++) {
    if (*s_every && writes[i].us > 100000) continue; /* long */
    s_erase = writes[i].erase;
    s_program = writes[i].program;
    start(fw_flash, writes[i].options);
    console_read(0x1100);
    unsigned n = 0;
    while (!s_done && n < 1000000) {
      console_read(0x80);
      n++;
    }
    CHECK(n + 2 >= in_cycles(writes[i].us) && n <= in_cycles(writes[i].us) + 1);
    stop();
  }
}

/* ---- The command channel, late and silent ------------------------------------- */

static void check_late(void) {
  start_banks(&F4, "channel.late=1000");
  for (int i = 0; i < 5; i++) console_cycle(0x1D10, 0, 0); /* a stay is one byte */
  pass(1300);
  CHECK(s_told == 1 && console_read(0x1C00) == 0x11);
  stop();
  start_banks(&F4, "channel.late=1000");
  for (int i = 0; i < 5; i++) {
    console_cycle((uint16_t)(0x1D01 + i), 0, 0);
    pass(9);
  }
  pass((unsigned)in_cycles(1000) - 50);
  CHECK(s_told == 0);
  pass(1);
  CHECK(s_told == 1 && console_read(0x1C00) == 2);
  pass(8);
  CHECK(s_told == 1);
  pass(1);
  CHECK(s_told == 2 && console_read(0x1C00) == 3);
  pass(100);
  CHECK(s_told == 5 && console_read(0x1C00) == 6 && channel_short == 0);
  stop();
  start_banks(&F4, "channel.late=never");
  console_cycle(0x1D01, 0, 0);
  pass(100000);
  CHECK(s_told == 0 && !s_end_code);
  stop();
  start_banks(&F4, "channel.late=5000");
  for (int i = 0; i < 257; i++) {
    CHECK(!s_end_code);
    console_cycle(0x1D01, 0, 0);
    pass(1);
  }
  CHECK(s_end_code == EMUMD2600_END_FAULT); /* it keeps 256 */
  stop();
  /* A byte sent in a page work is lost all the same. */
  start_banks(&F4, "time=1;channel.late=20");
  console_cycle(0x1FF5, 0, 0);
  pass(1);
  console_cycle(0x1FF4, 0, 0);
  console_cycle(0x1D01, 0, 0);
  pass(400);
  CHECK(s_told == 0);
  console_cycle(0x1D02, 0, 0);
  pass(400);
  CHECK(s_told == 1);
  stop();
  static const char *wrong[] = {"channel.late=soon", "time.slow=0", "time.slow=fast", "time.work=0x10", "time.page=-1",
                                "time.boot=", "time.slow=1.5.2"};
  for (unsigned i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
    start_banks(&F4, wrong[i]);
    CHECK(s_end_code == EMUMD2600_END_FAULT);
    stop();
  }
}

int main(void) {
  static const char *every[] = {"", ";every_cycle=1"};
  for (int i = 0; i < 2; i++) {
    s_every = every[i];
    check_work();
    check_race();
    check_after();
    check_twice();
    check_order();
    check_cores();
    check_interrupt();
    check_two();
    check_core1_again();
    check_banks();
    check_ram();
    check_page_work();
    check_start();
    check_flash();
    check_late();
    check_newer();
    check_between();
    check_half();
    check_beside();
    check_then();
    check_looks();
    check_stops();
  }
  return test_result("durations_test");
}
