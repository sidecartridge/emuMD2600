/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: banks_test.c
 * Description: The bank model: the switch is there at the next cycle, what
 *              counts as one read of a hotspot, two groups, the counter, the
 *              page work, hotspots with A12 low, slices, the schemes that are
 *              refused, and with VCSROM_MASK a hotspot that is not driven, RAM
 *              on the cartridge, a slice or a bank taken off the data bus, and
 *              data fetchers. Built with bytes and with the mask; tests/banks is the firmware's side.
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
static uint32_t s_own, s_own_bits; /* watchers of the firmware's own, before the scheme's */
static int s_after; /* one more, after it */
static bool s_stuff; /* and asks for bus stuffing */
static volatile bool s_reset;
/* Started again after s_scheme, one after the other; which ones did. */
static const BankScheme *s_again[4];
static bool s_twice; /* after s_reset, started once more */
static unsigned s_restarts;
static volatile bool s_tried;

extern bool romemul_stuffStart(void);
static void app_main(void) {
  romemul_start(s_rom[s_scheme->start]);
  if (s_stuff) romemul_stuffStart();
  for (uint32_t i = 0; i < s_own; i++) romemul_hotspotGroupStart(0x800 + 0x40 * i, s_own_bits);
  s_started = banks_start(s_rom, s_scheme);
  s_after = s_own ? romemul_hotspotGroupStart(0xC00, s_own_bits) : 0;
  banks_setPageWork(s_work);
  for (unsigned i = 0; s_again[i]; i++) {
    multicore_reset_core1();
    if (banks_start(s_rom, s_again[i])) s_restarts |= 1u << i;
  }
  s_tried = true;
  while (!s_reset) sleep_us(100);
  multicore_reset_core1();
  if (s_twice) banks_start(s_rom, s_scheme);
  for (;;) sleep_ms(1000);
}
const mdfw_app_t mdfw_app = {.name = "banks", .version = "v0", .main = app_main};

#ifdef VCSROM_MASK
#define DRIVEN 0xFF00u
#else
#define DRIVEN 0u
#endif

static uint32_t bank_or_slice(uint32_t offset, uint32_t frame) {
  /* The quarters that no group switches have the last slice, in each frame. */
  const uint32_t fixed = s_scheme->quarters * s_scheme->groups * 1024u;
  return s_scheme->quarters && offset >= fixed ? s_scheme->banks - 1u : frame;
}

static void start(const BankScheme *scheme, BanksPageWork work, const char *options) {
  s_scheme = scheme;
  s_work = work;
  s_reset = false;
  memset((void *)&vcsromBanks, 0, sizeof(vcsromBanks));
  memset((void *)&vcsromPageWork, 0, sizeof(vcsromPageWork));
  for (uint32_t b = 0; b < 16; b++) {
    for (uint32_t i = 0; i < 4096; i++) {
      s_rom[b][i] = (RomemulEntry)(DRIVEN | bank_or_slice(i, b));
    }
    for (uint32_t h = 0; scheme->groups && !scheme->valueAddr && h < scheme->banks && h < 16; h++) {
      s_rom[b][banks_hotspot(scheme, h)] = (RomemulEntry)(0x50 + b); /* no pin, with the mask */
    }
    /* What the 6507 writes is not driven, and what it reads there is 0. */
    for (uint32_t i = 0; i < scheme->ramSize; i++) {
      s_rom[b][scheme->ramWrite + i] = 0;
      s_rom[b][scheme->ramRead + i] = (RomemulEntry)DRIVEN;
    }
    for (uint32_t i = 0; i < scheme->regWriteSize; i++) s_rom[b][scheme->regWrite + i] = 0;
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

/* A cycle that is not on the cartridge, nor on what a scheme looks at. */
static void elsewhere(void) { console_cycle(0x0082, 0, 0); }

/* UA's: any mirror of its two addresses, and only the first access of a run
 * outside the cartridge. */
static void check_low(void) {
  static const BankScheme UA = {.name = "UA", .banks = 2, .first = 0x220, .groupStep = 0x20,
                                .lowMask = 0x260};
  start(&UA, quick_work, "");
  console_cycle(0x0240, 0, 0); /* it waits for A12 to rise first */
  CHECK(s_started && console_read(0x1000) == 0);
  console_cycle(0x0240, 0, 0);
  CHECK(console_read(0x1000) == 1 && vcsromBanks.current == 1);
  console_cycle(0x02A0, 0xAA, 1); /* a write is the same */
  CHECK(console_read(0x1000) == 0);
  console_cycle(0x1240, 0, 0); /* the cartridge's own */
  CHECK(console_read(0x1000) == 0 && vcsromBanks.switches == 2);
  elsewhere();
  console_cycle(0x0240, 0, 0); /* not the first of its run */
  CHECK(console_read(0x1000) == 0);
  console_cycle(0x0240, 0, 0);
  console_cycle(0x0220, 0, 0);
  CHECK(console_read(0x1000) == 1);
  CHECK(vcsromBanks.switches == 3 && vcsromBanks.strays == 0);
  CHECK(vcsromPageWork.calls == 0); /* only the plain hotspots' loop has it */
  stop();
  /* Its watcher's program fits twice. */
  s_restarts = 0;
  s_again[0] = s_again[1] = &UA;
  start(&UA, NULL, "");
  console_until_us(mdfw_time_us() + 200);
  CHECK(s_started && s_restarts == 1);
  memset(s_again, 0, sizeof(s_again));
  stop();
}

#ifdef VCSROM_MASK
/* E0's: each group of hotspots for its own quarter, and the last one fixed. */
static void check_slices(void) {
  static const BankScheme E0 = {.name = "E0", .banks = 8, .first = 0xFE0, .groupBits = 3,
                                .groups = 3, .quarters = 1, .start = 0x654};
  start(&E0, NULL, "");
  CHECK(s_started && vcsromBanks.current == 0x654);
  CHECK(console_read(0x1000) == 4 && console_read(0x17FF) == 5);
  CHECK(console_read(0x1BFF) == 6 && console_read(0x1C00) == 7);
  uint32_t shown[3] = {4, 5, 6}, switches = 0;
  for (uint32_t n = 0; n < 24; n++) {
    const uint32_t h = n * 5u % 24u;
    shown[h / 8] = h % 8;
    console_cycle((uint16_t)(0x1FE0 + h), 0, 0);
    /* The very next cycle, in the quarter that it changes. */
    CHECK(console_read((uint16_t)(0x1000 + h / 8 * 0x400)) == h % 8);
    for (uint32_t q = 0; q < 3; q++) CHECK(console_read((uint16_t)(0x13FF + q * 0x400)) == shown[q]);
    CHECK(console_read(0x1C00) == 7 && vcsromBanks.switches == ++switches);
    CHECK(vcsromBanks.current == (shown[2] << 8 | shown[1] << 4 | shown[0]));
  }
  CHECK(vcsromBanks.strays == 0);
  stop();
}

/* The Superchip's 128 bytes, with F8's two banks. */
static void check_ram(void) {
  static const BankScheme SC = {.name = "F8SC", .banks = 2, .first = 0xFF8, .groupBits = 1,
                                .groups = 1, .ramSize = 128, .ramRead = 0x80};
  memset((void *)&vcsromSuperchip, 0, sizeof(vcsromSuperchip));
  start(&SC, quick_work, "");
  CHECK(s_started && console_read(0x1085) == 0);
  CHECK(console_cycle(0x1005, 0x3C, 1).drive == 0 && !s_end_code);
  CHECK(console_read(0x1085) == 0x3C && console_read(0x1084) == 0); /* the very next cycle */
  console_cycle(0x1FF9, 0, 0); /* the same RAM in the other bank */
  CHECK(console_read(0x1100) == 1 && console_read(0x1085) == 0x3C);
  /* A read there and then the write, as an indexed store does: one stay. */
  console_cycle(0x107F, 0x11, 0);
  console_cycle(0x107F, 0x22, 1);
  CHECK(console_read(0x10FF) == 0x22 && vcsromSuperchip.writes == 2);
  /* A read alone writes what the bus had: nobody says that it is a read. */
  console_cycle(0x1010, 0x77, 0);
  CHECK(console_read(0x1090) == 0x77 && vcsromSuperchip.writes == 3);
  /* On the way to another address there: only the second. */
  console_cycle(0x1020, 0x88, 0);
  console_cycle(0x1021, 0x99, 1);
  CHECK(console_read(0x10A0) == 0 && console_read(0x10A1) == 0x99);
  CHECK(vcsromSuperchip.writes == 4 && vcsromSuperchip.rejects == 1);
  /* In a WSYNC the address is on the port for all its cycles. */
  s_bus_cycle += 60;
  console_cycle(0x1030, 0x44, 0);
  CHECK(console_read(0x10B0) == 0x44 && vcsromSuperchip.writes == 5);
  console_cycle(0x0005, 0x55, 1); /* A12 low */
  CHECK(console_read(0x1085) == 0x3C && vcsromSuperchip.writes == 5);
  CHECK(vcsromBanks.switches == 1 && vcsromBanks.strays == 0);
  console_cycle(0x1FF8, 0, 0);
  CHECK(console_read(0x1100) == 0 && vcsromPageWork.calls == 0);
  stop();

  /* No banks, and the write port above: CommaVid's. */
  static const BankScheme CV = {.name = "CV", .banks = 1, .ramSize = 1024, .ramWrite = 0x400};
  start(&CV, NULL, "");
  console_cycle(0x17FE, 0x5A, 1);
  CHECK(s_started && console_read(0x13FE) == 0x5A && console_read(0x1800) == 0);
  stop();
}

/* 3F: the slice is the last byte of a stay on $003F. */
static void check_value(void) {
  static const BankScheme TIGER = {.name = "3F", .banks = 4, .groups = 1, .quarters = 2,
                                   .valueAddr = 0x03F};
  start(&TIGER, NULL, "");
  CHECK(s_started && console_read(0x1000) == 0 && console_read(0x1800) == 3);
  console_cycle(0x003F, 2, 1);
  CHECK(console_read(0x1000) == 2 && console_read(0x17FF) == 2 && console_read(0x1800) == 3);
  console_cycle(0x003F, 0x3F, 0); /* a read, and then the write */
  console_cycle(0x003F, 5, 1);    /* of 4 slices: 1 */
  CHECK(console_read(0x1000) == 1 && vcsromBanks.current == 1);
  console_cycle(0x003E, 2, 1); /* Stella's would switch */
  console_cycle(0x103F, 0, 0);
  CHECK(console_read(0x1000) == 1 && vcsromBanks.switches == 2);
  console_cycle(0x003F, 0xFE, 0); /* and not on a read */
  CHECK(console_read(0x1000) == 2 && vcsromBanks.switches == 3 && vcsromBanks.strays == 0);
  stop();
  /* The quarters are taken once. */
  s_restarts = 0;
  s_again[0] = &TIGER;
  start(&TIGER, NULL, "");
  console_until_us(mdfw_time_us() + 200);
  CHECK(s_started && s_restarts == 0);
  memset(s_again, 0, sizeof(s_again));
  stop();
}

/* FE: the byte after an access to $01FE says the bank, from the next cycle. */
static void check_next(void) {
  static const BankScheme FE = {.name = "FE", .banks = 2, .valueAddr = 0x1FE, .valueNext = 1,
                                .valueShift = 5, .valueXor = 7};
  start(&FE, NULL, "");
  /* The operand of a JSR to $Dxxx in bank 0; bank 1 has $Fxxx there. */
  s_rom[0][0x102] = (RomemulEntry)(DRIVEN | 0xD0);
  s_rom[1][0x102] = (RomemulEntry)(DRIVEN | 0xF0);
  CHECK(s_started);
  console_cycle(0x01FF, 0xF1, 1);
  console_cycle(0x01FE, 0x02, 1);
  CHECK(console_read(0x1102) == 0xD0); /* still bank 0's */
  CHECK(console_read(0x1000) == 1 && vcsromBanks.current == 1);
  /* An RTS: the high byte that it pulls. */
  console_cycle(0x01FE, 0x02, 0);
  console_cycle(0x01FF, 0xF1, 0);
  CHECK(console_read(0x1000) == 0 && vcsromBanks.switches == 2);
  console_cycle(0x01FD, 0, 0); /* a nested call */
  console_cycle(0x01FC, 0, 1);
  CHECK(console_read(0x1102) == 0xD0 && console_read(0x1000) == 0 && vcsromBanks.switches == 2);
  /* With the stack at $FE, two accesses in a row: the second one's. */
  console_cycle(0x01FE, 0xF0, 0);
  console_cycle(0x01FE, 0xD1, 1);
  console_cycle(0x01FD, 0xF2, 1);
  CHECK(console_read(0x1000) == 1 && vcsromBanks.switches == 3);
  /* It is that cycle that decides, whatever its address, and no later one. */
  console_cycle(0x01FE, 0, 0);
  CHECK(console_read(0x1102) == 0xF0 && console_read(0x1000) == 0);
  CHECK(console_read(0x1000) == 0 && vcsromBanks.switches == 4 && vcsromBanks.strays == 0);
  /* Started again with bank 1 there, it believes that it is bank 0. */
  console_cycle(0x01FE, 0, 0);
  console_cycle(0x01FF, 0xD0, 0);
  CHECK(console_read(0x1000) == 1);
  s_twice = s_reset = true;
  console_until_us(mdfw_time_us() + 200);
  CHECK(console_read(0x1000) == 1 && vcsromBanks.current == 0);
  console_cycle(0x01FE, 0, 0);
  console_cycle(0x01FF, 0xF0, 0);
  CHECK(console_read(0x1000) == 1 && vcsromBanks.switches == 6);
  s_twice = false;
  stop();
}

/* DPC+: each fetcher's address has its next byte, in every bank. */
static const BankScheme DPCP = {.name = "DPCP", .banks = 6, .first = 0xFF6, .groupBits = 2,
                                .groups = 2, .start = 5, .regWrite = 0x28, .regWriteSize = 0x58,
                                .dpc = 1};
static uint8_t shown_at(uint32_t at) { return (uint8_t)(at ^ at >> 8 ^ 0x5A); }
static void point(uint32_t f, uint32_t at) {
  console_cycle((uint16_t)(0x1050 + f), (uint8_t)at, 1);
  elsewhere();
  console_cycle((uint16_t)(0x1068 + f), (uint8_t)(0xF0 | at >> 8), 1); /* four bits */
  CHECK(console_read(0x1100) == vcsromBanks.current);
}
static void check_fetchers(void) {
  uint8_t display[4096];
  for (uint32_t i = 0; i < sizeof(display); i++) display[i] = shown_at(i);
  banks_setDisplay(display);
  memset((void *)&vcsromDpc, 0, sizeof(vcsromDpc));
  start(&DPCP, NULL, "");
  CHECK(s_started && console_read(0x1100) == 5);
  for (uint32_t i = 0; i < 3; i++) {
    CHECK(console_read(0x1008) == shown_at(i));
    elsewhere();
  }
  CHECK(console_read(0x1009) == shown_at(0)); /* each has its own place */
  /* A stay is one read, and the byte does not change under it. */
  CHECK(console_read(0x100F) == shown_at(0) && console_read(0x100F) == shown_at(0));
  elsewhere();
  CHECK(console_read(0x100F) == shown_at(1) && vcsromDpc.reads == 6);
  for (uint32_t f = 0; f < 8; f++) {
    point(f, 0xFFF - f);
    for (uint32_t i = 0; i < 10; i++) { /* past the end, and round */
      CHECK(console_read((uint16_t)(0x1008 + f)) == shown_at((0xFFF - f + i) % 4096));
      if (i == 4) console_cycle((uint16_t)(0x1FF6 + f % 6), 0, 0);
      elsewhere();
    }
    CHECK(console_read(0x1100) == f % 6);
  }
  CHECK(vcsromDpc.writes == 16 && vcsromDpc.reads == 86);
  /* DF0WRITE goes on, DF1PUSH goes back, and who points there sees it. */
  point(0, 0x200);
  point(1, 0x201);
  point(2, 0x200);
  console_cycle(0x1078, 0xA1, 1); /* and read at the very next cycle */
  CHECK(console_read(0x100A) == 0xA1 && console_read(0x1008) == shown_at(0x201));
  console_cycle(0x1061, 0xB2, 1);
  CHECK(console_read(0x1009) == 0xB2);
  elsewhere();
  CHECK(console_read(0x1009) == shown_at(0x201) && banks_dpcDisplay()[0x200] == 0xB2);
  CHECK(vcsromDpc.ignored == 0 && vcsromDpc.rejects == 0);
  console_cycle(0x1058, 0, 1); /* the fast fetch, which the board has not */
  elsewhere();
  CHECK(vcsromDpc.ignored == 1);
  console_cycle(0x1050, 0x11, 0); /* on the way to another */
  console_cycle(0x1053, 0x22, 1);
  elsewhere();
  CHECK(vcsromDpc.rejects == 1 && vcsromDpc.writes == 25);
  CHECK(vcsromDpc.rejectAddr == (0x50u << 6 | 1u << 30));
  console_cycle(0x1FF4, 0, 0);
  CHECK(!s_end_code && vcsromBanks.strays == 1 && vcsromBanks.switches == 8);
  point(3, 0x345);
  console_cycle(0x1053, 0x10, 1); /* the low byte alone */
  CHECK(console_read(0x100B) == shown_at(0x310));
  point(4, 0);
  point(5, 0xFFF);
  console_cycle(0x1064, 0xC3, 1); /* back past the start, where another points */
  CHECK(console_read(0x100D) == 0xC3 && console_read(0x100C) == 0xC3);
  point(6, 0xFFF);
  console_cycle(0x107E, 0xD4, 1);
  CHECK(console_read(0x100E) == shown_at(0));
  stop();
}
#endif

static void check_refused(void) {
  static const struct {
    const char *why;
    BankScheme scheme;
  } bad[] = {
      {"groups", {.name = "none", .banks = 2}},
      {"groups", {.name = "three", .banks = 12, .first = 0xFF0, .groupBits = 2, .groups = 3}},
      {"a group", {.name = "wide", .banks = 2, .first = 0xF00, .groupBits = 8, .groups = 1}},
      {"power of two", {.name = "round", .banks = 3, .first = 0xFF0, .groupBits = 1, .groups = 1,
                        .counter = 1}},
      {"not two banks", {.name = "low", .banks = 3, .first = 0x220, .groupStep = 0x20, .lowMask = 0x260}},
      {"groups", {.name = "low8", .banks = 2, .first = 0x220, .groupBits = 1, .groups = 1, .lowMask = 0x260}},
#ifdef VCSROM_MASK
      {"no quarter", {.name = "all", .banks = 8, .first = 0xFE0, .groupBits = 3, .groups = 2, .quarters = 2}},
      {"power of two", {.name = "slices", .banks = 3, .groups = 1, .quarters = 2, .valueAddr = 0x3F}},
      {"power of two", {.name = "banks", .banks = 3, .valueAddr = 0x1FE, .valueNext = 1}},
      {"needs slices", {.name = "value", .banks = 2, .valueAddr = 0x1FE}},
#else
      {"VCSROM_MASK", {.name = "RAM", .banks = 1, .ramSize = 1024, .ramWrite = 0x400}},
      {"VCSROM_MASK", {.name = "E0", .banks = 8, .first = 0xFE0, .groupBits = 3, .groups = 3, .quarters = 1}},
      {"VCSROM_MASK", {.name = "3F", .banks = 4, .groups = 1, .quarters = 2, .valueAddr = 0x3F}},
      {"VCSROM_MASK", {.name = "FE", .banks = 2, .valueAddr = 0x1FE, .valueNext = 1, .valueShift = 5}},
      {"VCSROM_MASK", {.name = "DPCP", .banks = 6, .first = 0xFF6, .groupBits = 2, .groups = 2, .dpc = 1}},
#endif
  };
  for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    char said[40];
    snprintf(said, sizeof(said), "banks_start: %s ", bad[i].scheme.name);
    start(&bad[i].scheme, NULL, "");
    CHECK(!s_started && logged(said) && logged(bad[i].why));
    stop();
  }
}

/* A firmware's own watchers and a scheme's are the same four, of one width. */
static void check_shared(void) {
  static const struct {
    uint32_t own, bits;
    bool fits;
    int after;
  } c[] = {{2, 2, true, -1},   /* all four taken */
           {3, 2, false, -1},  /* the refused scheme has the fourth */
           {1, 3, false, 1}};  /* and none, if it is refused for its width */
  for (unsigned i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
    s_own = c[i].own;
    s_own_bits = c[i].bits;
    start(&F4, NULL, "");
    CHECK(s_started == c[i].fits && logged("earlier starts keep") == !c[i].fits);
    CHECK(s_after == c[i].after);
    if (s_started) {
      console_cycle(0x1FF6, 0, 0);
      CHECK(console_read(0x1000) == 2);
    }
    stop();
  }
  s_own = 0;
}

/* Bus stuffing is not for these builds, and the run says so. */
static void check_no_stuffing(void) {
  s_stuff = true;
  start(&F4, NULL, "");
#ifdef VCSROM_MASK
  CHECK(s_end_code == EMUMD2600_END_FAULT && strstr(s_end_why, "not with the drive mask"));
#else
  CHECK(s_end_code == EMUMD2600_END_FAULT && strstr(s_end_why, "no VCSROM_STUFF"));
#endif
  stop();
  s_stuff = false;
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
  check_low();
#ifdef VCSROM_MASK
  check_slices();
  check_ram();
  check_value();
  check_next();
  check_fetchers();
#endif
  check_refused();
  check_shared();
  check_no_stuffing();
  check_pins();
#ifdef VCSROM_MASK
  return test_result("banks_test, with the mask");
#else
  return test_result("banks_test");
#endif
}
