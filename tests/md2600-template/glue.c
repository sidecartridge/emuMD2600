/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: glue.c
 * Description: md2600-template's app as a .mdfw: its main.c as it is, and a
 *              stand-in for its bench (benchtest.c), which only means
 *              something on the real pins.
 *
 * Options: ask=MS  ask for the hand-over then, as tools/dev/swd.py does
 */
#include "mdfw.h"

#define main firmware_main
#include "main.c"
#undef main

static void run(void) { firmware_main(); }

const mdfw_app_t mdfw_app = {.name = MDFW_NAME, .version = MDFW_VERSION, .main = run};

void bench_poll(const RomemulEntry *rom) {
  (void)rom;
  static bool done;
  const int at = mdfw_option_int("ask", -1);
  if (done || at < 0 || mdfw_time_us() / 1000u < (uint64_t)at) return;
  done = true;
  vcsromNextChoice = 1;
  vcsromHandoverAsk = 1;
}
