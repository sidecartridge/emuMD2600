/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: handover_test.c
 * Description: The wait for a hand-over: the read that ends it and those that
 *              do not, its time, core 0's interrupts, and that it needs no
 *              watcher. tests/handover is the firmware's side.
 */
#include "console.h"

#include "handover.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "romemul.h"

#define WAIT_US 1000u

static uint8_t s_rom[4096] __attribute__((aligned(8192)));
static bool s_on_core1;
static uint32_t s_wait_us;
static volatile bool s_go;             /* the test's word to start the wait */
static volatile int s_seen;            /* -1: it waits */
static volatile uint64_t s_from, s_to; /* its time */
static volatile uint64_t s_timer_at;   /* when core 0's timer ran */
static int s_watch[3], s_fourth;

static int64_t timer(alarm_id_t id, void *arg) {
  (void)id;
  (void)arg;
  s_timer_at = time_us_64();
  return 0;
}

static void wait_for_it(void) {
  while (!s_go) sleep_us(10);
  add_alarm_in_us(WAIT_US / 4, timer, NULL, true);
  s_from = time_us_64();
  const bool seen = handover_waitTrigger(s_wait_us);
  s_to = time_us_64();
  s_seen = seen;
  for (;;) sleep_ms(1000);
}

static void app_main(void) {
  for (int i = 0; i < 3; i++) s_watch[i] = romemul_watchStart(HANDOVER_TRIGGER_ADDR);
  s_fourth = romemul_watchStart(HANDOVER_TRIGGER_ADDR);
  romemul_start(s_rom);
  if (s_on_core1) multicore_launch_core1(wait_for_it);
  else wait_for_it();
  for (;;) sleep_ms(1000);
}
const mdfw_app_t mdfw_app = {.name = "handover", .version = "v0", .main = app_main};

static void start(bool on_core1, const char *options) {
  s_wait_us = WAIT_US;
  s_on_core1 = on_core1;
  s_go = false;
  s_seen = -1;
  s_from = s_to = s_timer_at = 0;
  CHECK(console_on(options) == 0);
}
static void wait_starts(void) {
  s_go = true;
  for (int i = 0; !s_from && i < 1000; i++) console_cycle(0x80, 0, 0);
  CHECK(s_from);
}
static void stop(void) {
  CHECK(!s_end_code && !logged("modelled, not run"));
  s_plugin->power_off();
}

/* The read ends it, in its own cycle; on core 0 its timer, that waited, comes
 * first, in the next. */
static void check_seen(bool on_core1, const char *options) {
  start(on_core1, options);
  wait_starts();
  console_until_us(s_from + WAIT_US / 2);
  CHECK(s_seen == -1);
  console_cycle(0x1000 | HANDOVER_TRIGGER_ADDR, 0, 0);
  if (!on_core1) console_cycle(0x80, 0, 0);
  CHECK(s_seen == 1 && s_to == mdfw_time_us());
  /* All three watchers were in use, and saw it too. */
  CHECK(s_watch[0] == 1 && s_watch[1] == 2 && s_watch[2] == 3 && s_fourth == -1);
  for (int i = 0; i < 3; i++) CHECK(romemul_watchTake(s_watch[i]) == 1);
  /* Core 0's interrupts are off while it is core 0 that waits. */
  CHECK(on_core1 ? s_timer_at > 0 && s_timer_at < s_to : s_timer_at >= s_to);
  stop();
}

/* The reads that are not it, and one that came before the wait. */
static void check_not_seen(const char *options) {
  start(false, options);
  console_cycle(0x1000 | HANDOVER_TRIGGER_ADDR, 0, 0);
  wait_starts();
  console_cycle(HANDOVER_TRIGGER_ADDR, 0, 0); /* A12 low */
  console_cycle(0x1000 | (HANDOVER_TRIGGER_ADDR + 1u), 0, 0);
  console_cycle(0x1000 | (HANDOVER_TRIGGER_ADDR & 0x7FFu), 0, 0);
  console_until_us(s_from + WAIT_US - 5);
  CHECK(s_seen == -1);
  console_until_us(s_from + WAIT_US + 5);
  CHECK(s_seen == 0 && s_to - s_from >= WAIT_US && s_to - s_from <= WAIT_US + 1);
  console_cycle(0x1000 | HANDOVER_TRIGGER_ADDR, 0, 0); /* too late */
  CHECK(s_seen == 0);
  stop();
}

/* No time to look, even with the read on the port. */
static void check_no_time(void) {
  start(true, "");
  s_wait_us = 0;
  s_go = true;
  for (int i = 0; s_seen < 0 && i < 1000; i++) console_cycle(0x1000 | HANDOVER_TRIGGER_ADDR, 0, 0);
  CHECK(s_seen == 0);
  stop();
}

int main(void) {
  check_seen(false, "");
  check_seen(false, "every_cycle=1");
  check_seen(true, "");
  check_not_seen("");
  check_not_seen("every_cycle=1");
  check_no_time();
  return test_result("handover_test");
}
