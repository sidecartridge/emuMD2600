/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: main_test.c
 * Description: Checks a firmware whose main loop never returns
 *              (mdfw_app.main) through its life: init, sleeps, timers and
 *              alarms, a semaphore from an interrupt, watchdog scratch
 *              across a reboot and a power cycle, and one that does not
 *              start.
 *
 *   main_test
 */
#include "console.h"
#include "hardware/watchdog.h"
#include "pico/multicore.h"
#include "pico/sem.h"
#include "pico/stdlib.h"

/* ---- the firmware ---------------------------------------------------- */

static int s_step; /* how far main() has got */
static uint s_main_core = 99;
static uint32_t s_slept_at;
static unsigned s_boots, s_ticks, s_alarms, s_polls;
static semaphore_t s_sem;
static repeating_timer_t s_timer;

static bool on_timer(repeating_timer_t *rt) {
  (void)rt;
  s_ticks++;
  return true;
}

static int64_t on_alarm(alarm_id_t id, void *data) {
  (void)id;
  (void)data;
  s_alarms++;
  sem_release(&s_sem);
  return 0;
}

static int app_init(void) {
  s_boots++;
  s_step = 0;
  return mdfw_option_int("refuse", 0);
}

static bool app_poll(void) {
  s_polls++;
  return false;
}

static void app_main(void) {
  s_main_core = get_core_num();
  s_step = 1;
  if (watchdog_hw->scratch[3] == 0x1234u) { /* back from the reboot */
    CHECK(watchdog_caused_reboot());
    s_step = 100;
    for (;;) sleep_ms(1000);
  }
  sem_init(&s_sem, 0, 1);
  sleep_until(11000); /* waits for the 6507 */
  s_slept_at = time_us_32();
  s_step = 2;
  CHECK(add_repeating_timer_us(-1000, on_timer, NULL, &s_timer));
  CHECK(add_alarm_in_us(2500, on_alarm, NULL, true) > 0);
  sem_acquire_blocking(&s_sem);
  CHECK(s_ticks == 2 && s_alarms == 1);
  sleep_us(1000);
  CHECK(s_ticks == 3 && s_alarms == 1);
  CHECK(cancel_repeating_timer(&s_timer));
  s_step = 3;
  sleep_us(2000);
  CHECK(s_ticks == 3);
  watchdog_hw->scratch[3] = 0x1234u;
  watchdog_reboot(0, 0, 0);
  s_step = 99; /* it does not return */
}

const mdfw_app_t mdfw_app = {.name = "main", .version = "v0",
                             .init = app_init, .poll = app_poll, .main = app_main};

int main(void) {
  /* Nothing serves here, so the board runs its two seconds alone: past the
   * reboot, whose sleep is the last thing there is. */
  CHECK(console_on("") == 0);
  CHECK(s_main_core == 0 && get_core_num() == 0);
  CHECK(s_slept_at == 11000);
  CHECK(s_boots == 2 && s_step == 100);
  s_polls = 0;
  console_until_us(mdfw_time_us() + 10000);
  CHECK(s_polls > 100); /* poll beside main: an interrupt's place */
  s_plugin->power_off();

  /* A power cycle clears the scratch, so it all happens again. */
  s_boots = s_ticks = s_alarms = 0;
  CHECK(console_on("") == 0);
  CHECK(s_boots == 2 && s_step == 100);
  s_plugin->power_off();

  CHECK(console_on("refuse=5") == 5);
  CHECK(logged("the firmware did not start (5)"));
  CHECK(console_cycle(0x1000, 0, 0).drive == 0);
  return test_result("main_test");
}
