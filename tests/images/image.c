/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * image.c - the two firmwares of images_test: an app (APP) that jumps to
 * Booster, and a Booster (BOOSTER) that reboots, each some time after its start.
 * Each notes what it finds. Options: from=main, timer or core1, who does it; us=N,
 * when; watchdog=MS, a reboot that the app asks for before it jumps, at once or
 * with late=1 as it falls due; stay=1, a Booster that does not reboot; before=US,
 * an app that jumps then, and does not serve; hook=1, a flash write at its end, or 2, a panic.
 * Each start leaves a word in log.txt that is synced, and one that is not.
 */
#include <string.h>

#include "ff.h"
#include "hardware/flash.h"
#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include "mdfw.h"
#include "pico/multicore.h"
#include "pico/rand.h"
#include "pico/stdlib.h"

extern bool romemul_start(const uint8_t *rom);

#define FLASH_AT 0x100000u
#define HOOK_AT 0x200000u
#define LED 4u

static uint8_t s_rom[4096] __attribute__((aligned(4096)));
static uint32_t s_starts;  /* starts this RAM has seen */
static uint32_t s_set = 5; /* for the test to write */
static struct {
  uint32_t data;    /* s_set at the start */
  uint32_t scratch; /* counts the starts of both */
  uint32_t flash;   /* and so does this, in flash */
  uint32_t caused;
  uint32_t kept;
  uint64_t random;
} s_found;
static uint32_t __uninitialized_ram(s_kept);

static void leave(void) {
#ifdef APP
  const int ms = mdfw_option_int("watchdog", 0);
  if (ms) watchdog_reboot(0, 0, (uint32_t)ms);
  if (mdfw_option_int("late", 0)) sleep_us((uint64_t)ms * 1000u - 1u);
  poweronHostJump(0x20082000u, 0x10800101u);
#else
  if (mdfw_option_int("stay", 0)) return;
  watchdog_reboot(0, 0, 0);
#endif
}

static repeating_timer_t s_timer;
static bool on_timer(repeating_timer_t *rt) {
  (void)rt;
  leave();
  return false;
}
static void core1(void) {
  sleep_us((uint64_t)mdfw_option_int("us", 1000));
  leave();
  for (;;) sleep_ms(1000);
}

static void run(void) {
  s_starts++;
  s_found.data = s_set;
  s_found.scratch = ++watchdog_hw->scratch[0];
  s_found.caused = watchdog_caused_reboot();
  s_found.kept = s_kept;
  s_kept = s_found.scratch;
  s_found.random = get_rand_64();
  uint8_t page[FLASH_PAGE_SIZE];
  memcpy(page, mdfw_flash + FLASH_AT, sizeof(page));
  s_found.flash = ++page[0]; /* from 0xFF: 0 at the first */
  flash_range_erase(FLASH_AT, FLASH_SECTOR_SIZE);
  flash_range_program(FLASH_AT, page, sizeof(page));
  static FIL log;
  if (f_open(&log, "/log.txt", FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
    f_puts("synced ", &log);
    f_sync(&log);
    f_puts("lost ", &log);
  }
  gpio_init(LED);
  gpio_set_dir(LED, GPIO_OUT);
  gpio_put(LED, 1);
#ifdef APP
  const int before = mdfw_option_int("before", 0);
  if (before) {
    sleep_us((uint64_t)before);
    leave();
  }
#endif
  memset(s_rom, (int)(s_found.scratch * 16u + 3u), sizeof(s_rom));
  romemul_start(s_rom);

  const int us = mdfw_option_int("us", 1000);
  const char *from = mdfw_option("from");
  if (from && strcmp(from, "timer") == 0) {
    add_repeating_timer_us(us, on_timer, NULL, &s_timer);
  } else if (from && strcmp(from, "core1") == 0) {
    multicore_launch_core1(core1);
  } else {
    sleep_us((uint64_t)us);
    leave();
  }
  for (;;) sleep_ms(1000);
}

static void hook(void) {
  const int what = mdfw_option_int("hook", 0);
  if (what == 1) flash_range_erase(HOOK_AT, FLASH_SECTOR_SIZE);
  if (what == 2) panic("in shutdown()");
}

const mdfw_app_t mdfw_app = {.name = MDFW_NAME, .version = "v0", .main = run, .shutdown = hook};
