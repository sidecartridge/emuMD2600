/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: images_test.c
 * Description: Two images on one board, loaded as Stella loads the first: what
 *              goes from one to the other and what does not, and that each bus
 *              cycle is answered, counted and hashed once, whoever asks for the
 *              change and wherever it falls. tests/images is their firmware.
 *
 *   images_test APP.mdfw BOOSTER.mdfw
 */
#include <dlfcn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "emumd2600_plugin.h"

static int s_fails;
static char s_what[300]; /* the options of the run */
#define CHECK(c)                                                                 \
  do {                                                                           \
    if (!(c)) {                                                                  \
      fprintf(stderr, "FAIL %s:%d: %s [%s]\n", __FILE__, __LINE__, #c, s_what);  \
      s_fails++;                                                                 \
    }                                                                            \
  } while (0)

static const emumd2600_plugin_t *s_plugin;
static uint64_t s_cycle, s_served;
static uint32_t s_contentions;
static int s_ends;
static char s_why[200];

static void host_log(const char *line) {
  if (getenv("VERBOSE")) fprintf(stderr, "%s\n", line);
}
static void host_end_run(int code, const char *why) {
  fprintf(stderr, "the run ended: %d, %s\n", code, why);
  s_ends++;
  snprintf(s_why, sizeof(s_why), "%s", why);
}

static const emumd2600_variable_t *find(const char *name) {
  for (const emumd2600_variable_t *v = s_plugin->variables; v->name; v++) {
    if (!strcmp(v->name, name)) return v;
  }
  fprintf(stderr, "no variable %s\n", name);
  exit(1);
}
static uint64_t value(const char *name) {
  const emumd2600_variable_t *v = find(name);
  uint64_t n = 0;
  memcpy(&n, (const void *)v->at, v->size);
  return n;
}

static const char *s_booster, *s_card;
static void power_on(const char *options) {
  static char all[1024];
  static emumd2600_host_t host;
  snprintf(s_what, sizeof(s_what), "%s", options);
  for (char *p = s_what; *p; p++) if (*p == '\n') *p = ' ';
  snprintf(all, sizeof(all), "booster=%s\ncontention=count\n%s", s_booster, options);
  host = (emumd2600_host_t){.abi = EMUMD2600_PLUGIN_ABI, .sd_dir = s_card, .options = all, .clock_hz = 1182298,
                            .seed = 1, .log = host_log, .end_run = host_end_run};
  s_served = 0;
  s_contentions = 0;
  s_ends = 0;
  CHECK(s_plugin->power_on(&host, s_cycle) == 0);
}

/* One call, for `cycles` of a WSYNC. The hash is runtime.c's, made here from
 * what the 6507 got. */
static emumd2600_answer_t bus(unsigned cycles, uint16_t addr, int write) {
  s_cycle += cycles;
  const emumd2600_cycle_t c = {s_cycle - 1, addr, 0x55, (uint8_t)write};
  const emumd2600_answer_t a = s_plugin->bus(&c);
  s_served = (s_served ^ (c.cycle << 29 ^ (uint64_t)addr << 16 ^ (uint64_t)a.data << 8 ^ a.drive)) *
             0x100000001B3u;
  if (write && a.drive) s_contentions++;
  return a;
}

static uint32_t starts(void) {
  return (uint32_t)(value(value("mdfw.in_booster") ? "booster.s_found.scratch" : "s_found.scratch"));
}

/* Some 40 ms: four changes, each start with what the board kept. */
static void check_changes(const char *from, int us, unsigned wsync) {
  char options[100];
  snprintf(options, sizeof(options), "from=%s\nus=%d", from, us);
  power_on(options);
  /* It serves from its first cycle, or Booster does, if the jump came first. */
  uint32_t seen = 0, gap = 0, longest = 0;
  uint64_t random = 0;
  const uint64_t end = s_cycle + 48000;
  for (unsigned n = 0; s_cycle < end; n++) {
    const int write = n % 7 == 3;
    const emumd2600_answer_t a = bus(wsync && n % 20 == 19 ? wsync : 1, (uint16_t)(0x1000 | (n & 0xFF)), write);
    gap = a.drive ? 0 : gap + 1;
    if (gap > longest) longest = gap;
    const uint32_t now = starts();
    if (now == seen || !a.drive) continue;
    /* What it serves says which start it is, and it is served by who runs. */
    CHECK(a.data == (uint8_t)(now * 16u + 3u));
    if (seen) CHECK(now == seen + 1);
    const int in = (int)value("mdfw.in_booster");
    CHECK(in == (now % 2 == 0));
    CHECK(value(in ? "booster.s_starts" : "s_starts") == 1);
    CHECK(value(in ? "booster.s_found.data" : "s_found.data") == 5);
    CHECK((uint8_t)value(in ? "booster.s_found.flash" : "s_found.flash") ==
          (uint8_t)(value(in ? "booster.s_found.scratch" : "s_found.scratch") +
                    value("s_found.flash") - value("s_found.scratch")));
    CHECK(value(in ? "booster.s_found.caused" : "s_found.caused") == (now > 2));
    if (now > 2) CHECK(value(in ? "booster.s_found.kept" : "s_found.kept") != now - 2);
    CHECK(value("mdfw.emul_led_changes") == 2 * now - 1);
    const uint64_t r = value(in ? "booster.s_found.random" : "s_found.random");
    CHECK(r && r != random); /* it goes on, never again from the seed */
    random = r;
    seen = now;
  }
  CHECK(seen >= 5 && value("mdfw.changes") == seen - 1);
  CHECK(value("mdfw.served") == s_served);
  CHECK(value("mdfw.contentions") == s_contentions && s_contentions > 100);
  if (!wsync) CHECK(longest > 9400 && longest < 9520); /* 8 ms, whoever rebooted */
  CHECK(s_ends == 0);
  s_plugin->power_off();
}

/* The 6507 may stop for longer than an image lasts: the board goes on, cycle by
 * cycle, in one call. */
static void check_one_call(void) {
  uint64_t changes[2];
  for (int i = 0; i < 2; i++) {
    power_on("us=1000");
    if (i) bus(60000, 0x80, 0);
    else for (int n = 0; n < 60000; n++) bus(1, 0x80, 0);
    changes[i] = value("mdfw.changes");
    CHECK(value("mdfw.served") == s_served);
    s_plugin->power_off();
  }
  CHECK(changes[0] > 5 && changes[0] == changes[1]);
}

/* A script writes a variable of Booster's before it starts: it is gone then. */
static void check_early_write(void) {
  power_on("us=2000");
  *(volatile uint32_t *)find("booster.s_set")->at = 5000;
  while (!value("mdfw.in_booster")) bus(1, 0x80, 0);
  bus(1, 0x80, 0);
  CHECK(value("booster.s_found.data") == 5);
  CHECK(value("mdfw.declared_time") == 0);
  s_plugin->power_off();
}

/* The flash that Booster wrote is there after the power was off. */
static void check_power(void) {
  power_on("us=2000\nstay=1");
  while (!value("mdfw.in_booster")) bus(1, 0x80, 0);
  bus(1, 0x80, 0);
  const uint32_t flash = (uint32_t)value("booster.s_found.flash");
  s_plugin->power_off();
  power_on("us=2000");
  CHECK((uint8_t)value("s_found.flash") == (uint8_t)(flash + 1));
  CHECK(value("s_found.scratch") == 1 && !value("mdfw.in_booster"));
  s_plugin->power_off();
}

/* What the app's shutdown() writes, as it jumps, is its third write: with the
 * power cut there Booster never starts. */
static void check_cut(void) {
  power_on("us=2000\nhook=1\nflash.cut=3");
  for (int n = 0; n < 60000; n++) bus(1, 0x80, 0);
  CHECK(s_ends == 1 && strstr(s_why, "at flash write 3, "));
  CHECK(value("mdfw.flash_writes") == 2 && value("mdfw.changes") == 0);
  s_plugin->power_off();
  /* A panic there ends the run, once. */
  power_on("us=2000\nhook=2");
  for (int n = 0; n < 60000; n++) bus(1, 0x80, 0);
  CHECK(s_ends == 1 && strstr(s_why, "in shutdown()") && value("mdfw.changes") == 0);
  s_plugin->power_off();
}

/* What a jump, a reboot or a cut finds not synced is not on the card, whoever
 * wrote it; the end of the run closes the files. Two writes of the flash a start:
 * the app, Booster, the app again, and Booster is cut. */
static void check_card(void) {
  char folder[] = "/tmp/images-XXXXXX", path[40], text[100];
  s_card = mkdtemp(folder);
  snprintf(path, sizeof(path), "%s/log.txt", folder);
  for (int cut = 0; cut < 2; cut++) {
    remove(path);
    fclose(fopen(path, "w"));
    power_on(cut ? "us=2000\nflash.cut=8" : "us=2000\nstay=1");
    for (int n = 0; n < 60000; n++) bus(1, 0x80, 0);
    CHECK(s_ends == cut);
    s_plugin->power_off();
    FILE *f = fopen(path, "r");
    text[fread(text, 1, sizeof(text) - 1, f)] = 0;
    fclose(f);
    CHECK(strcmp(text, cut ? "synced synced synced " : "synced synced lost ") == 0);
  }
  remove(path);
  rmdir(folder);
  s_card = NULL;
}

/* The app's watchdog goes on counting in Booster, which would stay. */
static void check_watchdog(void) {
  power_on("us=1000\nwatchdog=5\nstay=1");
  while (!value("mdfw.in_booster")) bus(1, 0x80, 0);
  const uint64_t from = s_cycle;
  while (value("mdfw.in_booster") && s_cycle < from + 60000) bus(1, 0x80, 0);
  /* 5 ms, and the 8 of a reboot. */
  CHECK(s_cycle - from > 15300 && s_cycle - from < 15400);
  s_plugin->power_off();
  /* In the cycle of the jump, which one of these waits hits: the jump is first,
   * and no reboot caused it. */
  for (int us = 1000; us < 1004; us++) {
    char options[100];
    snprintf(options, sizeof(options), "us=%d\nwatchdog=5\nlate=1\nstay=1", us);
    power_on(options);
    while (!value("mdfw.in_booster")) bus(1, 0x80, 0);
    bus(1, 0x80, 0);
    CHECK(value("booster.s_found.caused") == 0);
    s_plugin->power_off();
  }
}

/* Booster's image has a [time] section, and the app's has none: the time is each
 * one's, but for the boot, which is the app's. */
static void check_time(void) {
  power_on("us=1000");
  while (!value("mdfw.in_booster")) bus(1, 0x80, 0);
  CHECK(value("mdfw.declared_time") == 2);
  const uint64_t from = s_cycle;
  while (!bus(1, 0x1000, 0).drive) {}
  /* It has written a sector and a page of the flash before it serves. */
  CHECK(s_cycle - from > 66900 && s_cycle - from < 67100);
  while (bus(1, 0x1000, 0).drive) {}
  unsigned dark = 1;
  while (!bus(1, 0x1000, 0).drive) dark++;
  CHECK(dark > 9400 && dark < 9520 && !value("mdfw.in_booster"));
  s_plugin->power_off();
  /* And so is the time that a cold console gives: here, none was declared. */
  power_on("before=20000\nstay=1");
  CHECK(!s_ends && value("mdfw.in_booster") && bus(1, 0x1000, 0).drive);
  s_plugin->power_off();
  /* With a flash that takes nothing it serves in time. */
  power_on("time=1\ntime.slow=0.001\nbefore=1000\nstay=1");
  CHECK(!s_ends && value("mdfw.in_booster") && bus(1, 0x1000, 0).drive);
  s_plugin->power_off();
  /* It serves, but reboots just before that read, which is 14.7 ms after the app
   * began: the app's boot counts, 8 ms, and not Booster's 3. */
  power_on("time=1\ntime.slow=0.001\nbefore=1000\nus=12000");
  CHECK(s_ends && strstr(s_why, " 13643 us after"));
  s_plugin->power_off();
}

int main(int argc, char **argv) {
  const bool timed = argc == 4 && strcmp(argv[3], "timed") == 0;
  if (argc != 3 && !timed) {
    fprintf(stderr, "usage: images_test APP.mdfw BOOSTER.mdfw [timed]\n");
    return 2;
  }
  s_booster = argv[2];
  /* Twice, as when the ROM is reloaded in a window. */
  for (int load = 0; load < 2; load++) {
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    const emumd2600_plugin_entry_t entry =
        lib ? (emumd2600_plugin_entry_t)dlsym(lib, EMUMD2600_PLUGIN_ENTRY) : NULL;
    if (!entry) {
      fprintf(stderr, "%s: not a plugin\n", argv[1]);
      return 1;
    }
    s_plugin = entry();
    s_cycle = 0;
    if (timed) {
      check_time();
      dlclose(lib);
      continue;
    }
    check_early_write(); /* before Booster has ever started */
    static const char *const from[] = {"main", "timer", "core1"};
    for (int i = 0; i < 3; i++) {
      check_changes(from[i], 1000, 0);
      check_changes(from[i], 1237, 76);
    }
    check_one_call();
    check_power();
    check_cut();
    check_card();
    check_watchdog();
    dlclose(lib);
  }
  if (s_fails) return 1;
  printf("images_test: OK\n");
  return 0;
}
