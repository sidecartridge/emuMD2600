/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: banks_test.c
 * Description: The bank model: the switch is there at the next cycle, what
 *              counts as one read of a hotspot, two groups, the counter, the
 *              page work, the schemes that are refused, and with VCSROM_MASK
 *              a hotspot that is not driven. Built with bytes and with the
 *              mask; tests/banks is the firmware's side.
 */
#include "console.h"

#include "banks.h"
#include "hardware/gpio.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "romemul.h"

static RomemulEntry s_rom[16][4096] __attribute__((aligned(8192)));
static const BankScheme *s_scheme;
static BanksPageWork s_work;
static bool s_started;
static volatile bool s_reset;
/* Started again after s_scheme, one after the other; which ones did. */
static const BankScheme *s_again[4];
static unsigned s_restarts;
static volatile bool s_tried;

static void app_main(void) {
  romemul_start(s_rom[s_scheme->start]);
  s_started = banks_start(s_rom, s_scheme);
  banks_setPageWork(s_work);
  for (unsigned i = 0; s_again[i]; i++) {
    multicore_reset_core1();
    if (banks_start(s_rom, s_again[i])) s_restarts |= 1u << i;
  }
  s_tried = true;
  while (!s_reset) sleep_us(100);
  multicore_reset_core1();
  for (;;) sleep_ms(1000);
}
const mdfw_app_t mdfw_app = {.name = "banks", .version = "v0", .main = app_main};

#ifdef VCSROM_MASK
#define DRIVEN 0xFF00u
#else
#define DRIVEN 0u
#endif

static void start(const BankScheme *scheme, BanksPageWork work, const char *options) {
  s_scheme = scheme;
  s_work = work;
  s_reset = false;
  memset((void *)&vcsromBanks, 0, sizeof(vcsromBanks));
  memset((void *)&vcsromPageWork, 0, sizeof(vcsromPageWork));
  for (uint32_t b = 0; b < 16; b++) {
    for (uint32_t i = 0; i < 4096; i++) s_rom[b][i] = (RomemulEntry)(DRIVEN | b);
    for (uint32_t h = 0; h < scheme->banks && h < 16; h++) {
      s_rom[b][banks_hotspot(scheme, h)] = (RomemulEntry)(0x50 + b); /* no pin, with the mask */
    }
  }
  CHECK(console_on(options) == 0);
}
static void stop(void) { s_plugin->power_off(); }

static const BankScheme F4 = {.name = "F4", .banks = 8, .first = 0xFF4, .groupBits = 2, .groups = 2};
static const BankScheme F6 = {.name = "F6", .banks = 3, .first = 0xFF4, .groupBits = 2, .groups = 1};
static const BankScheme JANE = {.name = "JANE", .banks = 4, .first = 0xFF0, .groupBits = 1,
                                .groups = 2, .groupStep = 8, .start = 1};
static const BankScheme F0 = {.name = "F0", .banks = 16, .first = 0xFF0, .groupBits = 1,
                              .groups = 1, .start = 15, .counter = 1};

static void check_switches(const char *options) {
  start(&F4, NULL, options);
  CHECK(s_started && console_read(0x1000) == 0);
  uint32_t switches = 0;
  for (int round = 0; round < 3; round++) {
    for (uint32_t b = 0; b < 8; b++) {
      const uint32_t bank = b * 5u % 8u; /* one group, then the other */
      const emumd2600_answer_t a = console_cycle((uint16_t)(0x1FF4 + bank), 0, 0);
#ifdef VCSROM_MASK
      CHECK(a.drive == 0);
#else
      CHECK(a.drive == 0xFF && a.data == 0x50 + bank); /* the new bank's, already */
#endif
      CHECK(console_read(0x1000) == bank); /* the very next cycle */
      CHECK(vcsromBanks.current == bank && vcsromBanks.switches == ++switches);
    }
  }
  CHECK(vcsromBanks.strays == 0);
  /* The same address with A12 low is not the cartridge's. */
  console_cycle(0x0FF4, 0, 0);
  CHECK(console_read(0x1000) == 3 && vcsromBanks.switches == switches);
  stop();
}

/* A watcher waits for the address to leave its group: a stay is one read, and
 * a neighbour read straight after is not seen, as on the board. */
static void check_visits(void) {
  start(&F4, NULL, "");
  for (int i = 0; i < 5; i++) console_cycle(0x1FF5, 0, 0);
  CHECK(vcsromBanks.switches == 1);
  console_cycle(0x1FF6, 0, 0);
  CHECK(console_read(0x1000) == 1 && vcsromBanks.switches == 1);
  console_cycle(0x1FF6, 0, 0);
  console_cycle(0x1FF9, 0, 0); /* the other group */
  CHECK(console_read(0x1000) == 5 && vcsromBanks.switches == 3);
  /* In a WSYNC the address is on the port for all its cycles. */
  s_bus_cycle += 60;
  console_cycle(0x1FF7, 0, 0);
  CHECK(console_read(0x1000) == 3 && vcsromBanks.switches == 4);
  /* A write switches too: the board has no line that tells them apart. */
  console_cycle(0x1FF4, 0xAA, 1);
#ifdef VCSROM_MASK
  CHECK(!s_end_code && console_read(0x1000) == 0);
#else
  CHECK(s_end_code == EMUMD2600_END_CONTENTION);
#endif
  stop();
}

static void check_schemes(void) {
  start(&F6, NULL, "");
  console_cycle(0x1FF7, 0, 0); /* in the group, and no bank's */
  CHECK(console_read(0x1000) == 0 && vcsromBanks.strays == 1 && vcsromBanks.switches == 0);
  stop();

  start(&JANE, NULL, "");
  CHECK(console_read(0x1000) == 1 && vcsromBanks.current == 1);
  console_cycle(0x1FF9, 0, 0);
  CHECK(console_read(0x1000) == 3);
  console_cycle(0x1FF0, 0, 0);
  CHECK(console_read(0x1000) == 0 && vcsromBanks.strays == 0);
  stop();

  start(&F0, NULL, "");
  CHECK(console_read(0x1000) == 15);
  for (uint8_t i = 0; i < 20; i++) {
    console_cycle(0x1FF0, 0, 0);
    CHECK(console_read(0x1000) == i % 16);
  }
  console_cycle(0x1FF1, 0, 0);
  CHECK(console_read(0x1000) == 3 && vcsromBanks.strays == 1);
  stop();
}

/* Core 1 off, nothing switches. */
static void check_reset(void) {
  start(&F4, NULL, "");
  console_cycle(0x1FF6, 0, 0);
  s_reset = true;
  console_until_us(mdfw_time_us() + 200);
  console_cycle(0x1FF9, 0, 0);
  CHECK(console_read(0x1000) == 2 && vcsromBanks.switches == 1);
  stop();
}

/* The work runs at each switch to bank 0, once it is served. A read of a
 * hotspot while it runs is served late. */
static void quick_work(void) {
  for (int b = 0; b < 8; b++) s_rom[b][0x800] = (RomemulEntry)(DRIVEN | (0x80u + vcsromPageWork.calls));
}
static void slow_work(void) { sleep_us(100); }
static void check_page_work(void) {
  start(&F4, quick_work, "");
  console_cycle(0x1FF5, 0, 0);
  console_read(0x1000);
  CHECK(vcsromPageWork.calls == 0);
  console_cycle(0x1FF4, 0, 0);
  CHECK(console_read(0x1800) == 0x80 && vcsromPageWork.calls == 1);
  CHECK(vcsromPageWork.late == 0 && vcsromPageWork.lastCycles == 0);
  stop();

  start(&F4, slow_work, "");
  console_cycle(0x1FF5, 0, 0);
  console_read(0x1000);
  console_cycle(0x1FF4, 0, 0);
  CHECK(console_read(0x1000) == 0);
  console_cycle(0x1FF7, 0, 0);
  CHECK(console_read(0x1000) == 0); /* core 1 is busy */
  for (int i = 0; i < 130; i++) console_cycle(0x80, 0, 0);
  CHECK(console_read(0x1000) == 3);
  CHECK(vcsromPageWork.calls == 1 && vcsromPageWork.late == 1);
  /* 100 us of a 150 MHz clock, to a 6507 cycle or two (127 each). */
  CHECK(vcsromPageWork.maxCycles > 14746 && vcsromPageWork.maxCycles < 15300);
  stop();
}

/* Reads during a work wait, four of each group, and the first group's go
 * first: not the order they were read in. */
static void check_queue(void) {
  start(&F4, slow_work, "");
  console_cycle(0x1FF4, 0, 0);
  static const uint16_t reads[] = {0x1FF9, 0x1FF5, 0x1FF9, 0x1FF6, 0x1FFA, 0x1FF7,
                                   0x1FFB, 0x1FF5, 0x1FF9, 0x1FF6, 0x1FF8};
  for (unsigned i = 0; i < sizeof(reads) / sizeof(reads[0]); i++) {
    console_cycle(reads[i], 0, 0);
    console_cycle(0x80, 0, 0);
  }
  CHECK(vcsromBanks.switches == 1);
  for (int i = 0; i < 130; i++) console_cycle(0x80, 0, 0);
  /* Group 0: 1 2 3 1, and the 2 is lost. Group 1: 5 5 6 7, and 5 4 are lost. */
  CHECK(console_read(0x1000) == 7 && vcsromBanks.switches == 9 && vcsromBanks.strays == 0);
  CHECK(vcsromPageWork.calls == 1 && vcsromPageWork.late == 1);
  stop();

  /* A counter's bank 0 is no moment for the work. */
  start(&F0, quick_work, "");
  console_cycle(0x1FF0, 0, 0);
  CHECK(console_read(0x1000) == 0 && vcsromPageWork.calls == 0);
  stop();
}

/* A start's watchers are never given back, nor is their width changed. */
static void check_again(void) {
  static const BankScheme F8 = {.name = "F8", .banks = 2, .first = 0xFF8, .groupBits = 1, .groups = 1};
  s_restarts = 0;
  s_tried = false;
  s_again[0] = &F8;
  s_again[1] = &F4;
  s_again[2] = &F4;
  start(&F4, NULL, "");
  console_until_us(mdfw_time_us() + 200);
  CHECK(s_tried && s_started && s_restarts == 2);
  memset(s_again, 0, sizeof(s_again));
  stop();
  start(&F8, NULL, ""); /* a new boot has them all */
  CHECK(s_started);
  stop();
}

static void check_refused(void) {
  static const BankScheme bad[] = {
      {.name = "SC", .banks = 8, .first = 0xFF4, .groupBits = 2, .groups = 2, .ramSize = 128},
      {.name = "E0", .banks = 8, .first = 0xFE0, .groupBits = 3, .groups = 2, .quarters = 1},
      {.name = "UA", .banks = 2, .first = 0x220, .lowMask = 0x260},
      {.name = "FE", .banks = 2, .valueAddr = 0x1FE},
      {.name = "DPCP", .banks = 6, .first = 0xFF6, .groupBits = 2, .groups = 2, .dpc = 1},
      {.name = "three", .banks = 12, .first = 0xFF0, .groupBits = 2, .groups = 3}};
  for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    char said[40];
    snprintf(said, sizeof(said), "banks_start: %s ", bad[i].name);
    start(&bad[i], NULL, "");
    CHECK(!s_started && logged(said));
    stop();
  }
}

/* What the pins have while a hotspot is read: with the mask, the bus's own. */
static void check_pins(void) {
  start(&F4, NULL, "");
  console_cycle(0x1FF6, 0x3C, 0);
#ifdef VCSROM_MASK
  CHECK((uint8_t)(gpio_get_all64() >> 32) == 0x3C);
#else
  CHECK((uint8_t)(gpio_get_all64() >> 32) == 0x52);
#endif
  s_rom[2][5] = (RomemulEntry)(sizeof(RomemulEntry) == 2 ? 0x0FA5 : 0xA5); /* four pins */
  const emumd2600_answer_t a = console_cycle(0x1005, 0x3C, 0);
#ifdef VCSROM_MASK
  CHECK(a.drive == 0x0F && a.data == 0xA5);
  CHECK((uint8_t)(gpio_get_all64() >> 32) == 0x35);
#else
  CHECK(a.drive == 0xFF && a.data == 0xA5);
#endif
  stop();
}

int main(void) {
  check_switches("");
  check_switches("every_cycle=1");
  check_visits();
  check_schemes();
  check_reset();
  check_page_work();
  check_queue();
  check_again();
  check_refused();
  check_pins();
#ifdef VCSROM_MASK
  return test_result("banks_test, with the mask");
#else
  return test_result("banks_test");
#endif
}
