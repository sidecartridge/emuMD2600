/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: channel_test.c
 * Description: The command channel's capture: one byte from each stay on the
 *              pages, taken in its first cycle and seen by core 0 at once;
 *              core 1's own loop and a bank scheme's; what a page work and a
 *              reset of core 1 lose. tests/banks is the firmware's side.
 */
#include "console.h"

#include "banks.h"
#include "channel.h"
#include "hardware/structs/m33.h"
#include "hardware/structs/sio.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "romemul.h"

static RomemulEntry s_rom[16][4096] __attribute__((aligned(8192)));
static const BankScheme *s_scheme; /* NULL: core 1's own loop */
static volatile uint32_t s_answers;
static volatile bool s_reset, s_core0_reads;

static volatile bool s_work_reads;
static volatile uint32_t s_work_took;
static void slow_work(void) {
  const uint32_t from = m33_hw->dwt_cyccnt;
  sleep_us(100);
  s_work_took = m33_hw->dwt_cyccnt - from;
  if (s_work_reads) (void)sio_hw->gpio_in;
}

/* Core 0 answers each byte in the ROM, having looked for it in a variable. */
static void app_main(void) {
  romemul_start(s_rom[0]);
  if (s_scheme) {
    banks_start(s_rom, s_scheme);
    banks_setPageWork(slow_work);
  } else {
    multicore_launch_core1(channel_loop);
  }
  for (;;) {
    while (s_answers < channel_count) {
      const uint8_t byte = (uint8_t)channel_bytes[s_answers % 256];
      for (int b = 0; b < 16; b++) s_rom[b][0xC00] = (RomemulEntry)(0xFF00u | (uint8_t)(byte + 1));
      s_answers++;
    }
    if (s_reset) {
      multicore_reset_core1();
      s_reset = false;
    }
    if (s_core0_reads) (void)sio_hw->gpio_in;
    tight_loop_contents();
  }
}
const mdfw_app_t mdfw_app = {.name = "channel", .version = "v0", .main = app_main};

static const BankScheme F4 = {.name = "F4", .banks = 8, .first = 0xFF4, .groupBits = 2, .groups = 2};
static const BankScheme F0 = {.name = "F0", .banks = 16, .first = 0xFF0, .groupBits = 1,
                              .groups = 1, .counter = 1};

static void start(const BankScheme *scheme, const char *options) {
  s_scheme = scheme;
  s_reset = s_core0_reads = s_work_reads = false;
  s_answers = channel_count = channel_short = 0;
  memset((void *)&vcsromBanks, 0, sizeof(vcsromBanks));
  memset((void *)&vcsromPageWork, 0, sizeof(vcsromPageWork));
  for (int b = 0; b < 16; b++) {
    for (int i = 0; i < 4096; i++) s_rom[b][i] = (RomemulEntry)(0xFF00u | (unsigned)b);
  }
  CHECK(console_on(options) == 0);
  for (int i = 0; i < 100; i++) console_cycle(0x80, 0, 0);
}
static void stop(void) {
  CHECK(channel_short == 0);
  s_plugin->power_off();
}

static void check_bytes(const BankScheme *scheme, const char *options) {
  start(scheme, options);
  for (unsigned i = 0; i < 256; i++) {
    console_cycle((uint16_t)(0x1D00 + i), 0, 0);
    /* The very next cycle has the answer, wherever core 0 was in its wait. */
    CHECK(console_read(0x1C00) == (uint8_t)(i + 1));
    CHECK(channel_count == i + 1 && channel_bytes[i] == 0xD00 + i);
    for (unsigned n = i % 70; n; n--) console_cycle(0x80, 0, 0);
  }
  /* A12 low, and the pages beside it. */
  console_cycle(0x0D55, 0, 0);
  console_cycle(0x1CFF, 0, 0);
  console_cycle(0x1E00, 0, 0);
  CHECK(channel_count == 256);
  stop();
}

/* A stay is one byte, its first, wherever it goes on the pages. */
static void check_stays(const BankScheme *scheme) {
  start(scheme, "");
  for (int i = 0; i < 5; i++) console_cycle(0x1D11, 0, 0);
  console_cycle(0x1D22, 0, 0);
  console_cycle(0x1A33, 0, 0); /* the other page, without leaving them */
  CHECK(channel_count == 1 && channel_bytes[0] == 0xD11);
  console_cycle(0x80, 0, 0);
  console_cycle(0x1A33, 0, 0);
  CHECK(channel_count == 2 && channel_bytes[1] == 0xA33);
  console_cycle(0x80, 0, 0);
  s_bus_cycle += 60; /* a WSYNC with the address on the port */
  console_cycle(0x1D44, 0, 0);
  CHECK(channel_count == 3 && channel_bytes[2] == 0xD44);
  stop();
}

static void check_banks(void) {
  start(&F4, "");
  console_cycle(0x1FF6, 0, 0);
  console_cycle(0x1D01, 0, 0);
  CHECK(channel_count == 1 && console_read(0x1000) == 2);
  /* In a page work core 1 hears nothing. */
  console_cycle(0x1FF4, 0, 0);
  console_cycle(0x1D02, 0, 0);
  for (int i = 0; i < 20; i++) console_cycle(0x80, 0, 0);
  CHECK(channel_count == 1);
  /* But a stay that outlasts it. */
  for (int i = 0; i < 120; i++) console_cycle(0x1D03, 0, 0);
  CHECK(vcsromPageWork.calls == 1 && channel_count == 2 && channel_bytes[1] == 0xD03);
  stop();

  /* A switch that waits goes before a byte: here to bank 0, so to a work. */
  start(&F4, "");
  console_cycle(0x1FF4, 0, 0);
  console_cycle(0x80, 0, 0);
  console_cycle(0x1FF4, 0, 0);
  for (int i = 0; i < 180; i++) console_cycle(0x1D05, 0, 0);
  CHECK(vcsromPageWork.calls == 1 && channel_count == 0);
  for (int i = 0; i < 80; i++) console_cycle(0x1D05, 0, 0);
  CHECK(vcsromPageWork.calls == 2 && channel_count == 1);
  stop();

  /* The first of two switches that wait, a byte, and then the second. */
  start(&F4, "");
  console_cycle(0x1D01, 0, 0);
  console_cycle(0x1FF4, 0, 0);
  console_cycle(0x80, 0, 0);
  console_cycle(0x1FF5, 0, 0);
  console_cycle(0x80, 0, 0);
  console_cycle(0x1FF4, 0, 0);
  for (int i = 0; i < 130; i++) console_cycle(0x1D05, 0, 0);
  CHECK(vcsromBanks.switches == 3 && vcsromPageWork.calls == 1);
  CHECK(channel_count == 2 && channel_bytes[1] == 0xD05);
  CHECK(s_work_took > 14746 && s_work_took < 15300); /* the counter goes on after a byte */
  stop();

  /* A work that reads the pins stops core 1, and the log says so. */
  start(&F4, "");
  s_work_reads = true;
  console_cycle(0x1FF4, 0, 0);
  for (int i = 0; i < 130; i++) console_cycle(0x80, 0, 0);
  console_cycle(0x1D05, 0, 0);
  CHECK(channel_count == 0 && logged("that loop is modelled, not run"));
  stop();

  /* The power goes with a byte not taken: it is no byte of the next start. */
  start(&F4, "");
  console_cycle(0x1FF4, 0, 0);
  console_cycle(0x1D06, 0, 0);
  stop();
  start(&F4, "");
  CHECK(channel_count == 0);
  stop();

  start(&F0, "");
  CHECK(logged("does not hear the command channel"));
  console_cycle(0x1D01, 0, 0);
  console_cycle(0x1FF0, 0, 0);
  CHECK(channel_count == 0 && console_read(0x1000) == 1);
  stop();

  /* Nor does the loop that takes what is written to RAM on the cartridge. */
  static const BankScheme CV = {.name = "CV", .banks = 1, .ramSize = 1024, .ramWrite = 0x400};
  start(&CV, "");
  s_rom[0][0x405] = 0; /* not driven */
  CHECK(logged("does not hear the command channel"));
  console_cycle(0x1D01, 0, 0);
  console_cycle(0x1405, 0x42, 1);
  CHECK(channel_count == 0 && console_read(0x1005) == 0x42);
  stop();
}

static void check_core1(const BankScheme *scheme) {
  start(scheme, "");
  CHECK(scheme || logged("it is the command channel's capture"));
  s_reset = true;
  for (int i = 0; i < 100; i++) console_cycle(0x80, 0, 0);
  CHECK(!s_reset);
  console_cycle(0x1D01, 0, 0);
  CHECK(console_read(0x1000) == 0 && channel_count == 0);
  stop();
}

/* Only core 1's loop is the capture: core 0 in one waits for good. */
static void check_core0(void) {
  start(NULL, "");
  s_core0_reads = true;
  for (int i = 0; i < 100; i++) console_cycle(0x80, 0, 0);
  CHECK(logged("core 0 reads the pins' registers itself"));
  console_cycle(0x1D07, 0, 0);
  console_cycle(0x80, 0, 0);
  CHECK(channel_count == 1 && s_answers == 0);
  stop();
}

int main(void) {
  check_bytes(NULL, "");
  check_bytes(NULL, "every_cycle=1");
  check_bytes(&F4, "");
  check_stays(NULL);
  check_stays(&F4);
  check_banks();
  check_core1(NULL);
  check_core1(&F4);
  check_core0();
  return test_result("channel_test");
}
