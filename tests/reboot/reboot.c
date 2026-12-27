/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: reboot.c
 * Description: The firmware reboot_test loads. At each start it notes
 *              what it finds of its last run: its RAM (a counter and an
 *              initialised variable it changes), watchdog scratch 0 and a
 *              count kept in flash. A mark on the bus makes it reboot
 *              through the watchdog.
 */
#include <stdarg.h>
#include <string.h>

#include "hardware/flash.h"
#include "hardware/watchdog.h"
#include "mdfw.h"
#include "pico/multicore.h"
#include "pico/runtime_init.h"
#include "pico/stdlib.h"

/* Before main(), in the order of the priorities and not of the source, as the
 * digits 1, 2, 3 and 4. 4 is each core's: core 1 has it alone. */
static unsigned s_before[2];
static void add(unsigned digit) {
  s_before[get_core_num()] = s_before[get_core_num()] * 10 + digit;
}
static void third(void) { add(3); }
static void first(void) { add(1); }
static void second(void) { add(2); }
static void each(void) { add(4); }
PICO_RUNTIME_INIT_FUNC_PER_CORE(each, "00100");
PICO_RUNTIME_INIT_FUNC_RUNTIME(third, "11001");
PICO_RUNTIME_INIT_FUNC_HW(first, PICO_RUNTIME_INIT_EARLIEST);
PICO_RUNTIME_INIT_FUNC_HW(second, "00099");
static void core1(void) {
  for (;;) sleep_ms(1000);
}

extern bool romemul_start(const uint8_t *rom);
extern int romemul_watchStart(uint32_t addr);
extern uint32_t romemul_watchTake(int watch);

#define REBOOT_MARK 0xE10u
#define FLASH_AT 0x100000u

static uint8_t s_rom[4096] __attribute__((aligned(4096)));

static unsigned s_runs;     /* starts this RAM has seen */
static unsigned s_data = 7; /* an initialised variable */
static struct {
  unsigned data;            /* as found */
  unsigned scratch;         /* counts the starts */
  unsigned flash;           /* and so does this, in flash */
  unsigned caused;          /* watchdog_caused_reboot() */
} s_found;

static unsigned __uninitialized_ram(s_kept)[2]; /* word 0 counts the reboots */

static repeating_timer_t s_timer;
static bool on_timer(repeating_timer_t *rt) {
  (void)rt;
  panic("in a timer");
}

static void debug(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
}

static void app_main(void) {
  if (mdfw_option_int("panic", 0)) { /* before it serves, and after a reboot */
    if (!watchdog_caused_reboot()) watchdog_reboot(0, 0, 0);
    add_repeating_timer_us(100, on_timer, NULL, &s_timer);
    for (;;) sleep_ms(1);
  }
  if (mdfw_option_int("print", 0)) {
    printf("one %d\n", 1);
    printf("two\n");
    puts("three");
    putchar('4');
    putchar('\n');
    debug("five %d\n", 5);
    printf("six"); /* no end of line */
  }
  s_runs++;
  multicore_launch_core1(core1);
  s_found.data = s_data;
  s_data = 99;
  s_found.scratch = ++watchdog_hw->scratch[0];
  uint8_t page[FLASH_PAGE_SIZE];
  memcpy(page, mdfw_flash + FLASH_AT, sizeof(page));
  page[0] = page[0] == 0xFF ? 1 : (uint8_t)(page[0] + 1);
  flash_range_erase(FLASH_AT, FLASH_SECTOR_SIZE);
  flash_range_program(FLASH_AT, page, sizeof(page));
  s_found.flash = page[0];
  s_found.caused = watchdog_caused_reboot();
  if (s_found.caused) s_kept[0]++;
  romemul_start(s_rom);
  const int mark = romemul_watchStart(REBOOT_MARK);
  for (;;) {
    if (romemul_watchTake(mark)) watchdog_reboot(0, 0, 0);
  }
}

const mdfw_app_t mdfw_app = {.name = MDFW_NAME, .version = MDFW_VERSION, .main = app_main};
