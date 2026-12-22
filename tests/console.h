/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: console.h
 * Description: The least of a console, for the runtime's tests: bus cycles
 *              for a firmware built into the same program, and what a board
 *              says back.
 */
#ifndef TESTS_CONSOLE_H
#define TESTS_CONSOLE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emumd2600_plugin.h"
#include "mdfw.h"

static int s_fails;
#define CHECK(c)                                                   \
  do {                                                             \
    if (!(c)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
      s_fails++;                                                   \
    }                                                              \
  } while (0)

static char s_log[8192];
static void host_log(const char *line) {
  if (getenv("VERBOSE")) fprintf(stderr, "%s\n", line);
  const size_t n = strlen(s_log);
  snprintf(s_log + n, sizeof(s_log) - n, "%s\n", line);
}

static int s_end_code;
static char s_end_why[500];
static void host_end_run(int code, const char *why) {
  if (s_end_code) return;
  s_end_code = code;
  snprintf(s_end_why, sizeof(s_end_why), "%s", why);
}

static const emumd2600_plugin_t *s_plugin;
static uint64_t s_bus_cycle; /* the next one's number */

static emumd2600_host_t s_console = {.abi = EMUMD2600_PLUGIN_ABI, .sd_dir = "/tmp",
                                     .options = "", .clock_hz = 1182298, .seed = 1,
                                     .log = host_log, .end_run = host_end_run};

static __attribute__((unused)) int console_on(const char *options) {
  if (!s_plugin) s_plugin = emumd2600_plugin_v1();
  s_log[0] = 0;
  s_end_code = 0;
  s_end_why[0] = 0;
  s_console.options = options;
  return s_plugin->power_on(&s_console, s_bus_cycle);
}

static __attribute__((unused)) emumd2600_answer_t console_cycle(uint16_t addr, uint8_t data,
                                                                int write) {
  const emumd2600_cycle_t c = {s_bus_cycle++, addr, data, (uint8_t)write};
  return s_plugin->bus(&c);
}

static __attribute__((unused)) uint8_t console_read(uint16_t addr) {
  const emumd2600_answer_t a = console_cycle(addr, 0, 0);
  return a.data & a.drive;
}

/* The 6507 reads its RAM until the board's clock is there. */
static __attribute__((unused)) void console_until_us(uint64_t us) {
  while (mdfw_time_us() < us) console_cycle(0x80, 0, 0);
}

static __attribute__((unused)) int logged(const char *text) { return strstr(s_log, text) != NULL; }

static __attribute__((unused)) int test_result(const char *name) {
  printf("%s: %s\n", name, s_fails ? "FAIL" : "OK");
  return s_fails ? 1 : 0;
}

#endif
