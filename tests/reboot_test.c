/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: reboot_test.c
 * Description: Checks that a reboot and a power cycle start the firmware
 *              from fresh RAM, as on an RP2350, while flash survives both
 *              and watchdog scratch survives the reboot only. The values are read as a
 *              report does, by mdfw.ini's [variables]. Loads
 *              tests/reboot as Stella loads a .mdfw; VERBOSE=1 shows the
 *              log.
 *
 *   reboot_test tests/reboot/build/reboot.mdfw
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emumd2600_plugin.h"

static int s_fails;
#define CHECK(c)                                                   \
  do {                                                             \
    if (!(c)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
      s_fails++;                                                   \
    }                                                              \
  } while (0)

static const emumd2600_plugin_t *s_plugin;
static uint64_t s_cycle;

static char s_log[4096];
static void host_log(const char *line) {
  const size_t n = strlen(s_log);
  snprintf(s_log + n, sizeof(s_log) - n, "%s\n", line);
  if (getenv("VERBOSE")) fprintf(stderr, "%s\n", line);
}
static int s_end_expected, s_ends;
static void host_end_run(int code, const char *why) {
  s_ends++;
  if (code == s_end_expected) return;
  fprintf(stderr, "FAIL the firmware ended the run: %d, %s\n", code, why);
  s_fails++;
}

static void read_at(uint16_t addr) {
  const emumd2600_cycle_t c = {s_cycle++, addr, 0, 0};
  s_plugin->bus(&c);
}

/* The board lets the bus go for some 8 ms, then serves again. */
static void reboot(void) {
  read_at(0x1E10);
  read_at(0x1000);
  unsigned gap = 0;
  for (;; gap++) {
    const emumd2600_cycle_t c = {s_cycle++, 0x1000, 0, 0};
    if (s_plugin->bus(&c).drive || gap > 20000) break;
  }
  CHECK(gap > 9000 && gap < 10000);
}

static unsigned variable(const char *name) {
  for (const emumd2600_variable_t *v = s_plugin->variables; v->name; v++) {
    if (!strcmp(v->name, name) && v->size == 4) return *(const volatile unsigned *)v->at;
  }
  fprintf(stderr, "FAIL no variable %s\n", name);
  s_fails++;
  return 0;
}

/* What the firmware found at its last start. */
static void expect(unsigned scratch, unsigned flash, unsigned caused) {
  CHECK(variable("s_runs") == 1);
  CHECK(variable("s_found.data") == 7);
  CHECK(variable("s_found.scratch") == scratch);
  CHECK(variable("s_found.flash") == flash);
  CHECK(variable("s_found.caused") == caused);
  CHECK(variable("s_before[0]") == 1234 && variable("s_before[1]") == 4);
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: reboot_test REBOOT.mdfw\n");
    return 2;
  }
  void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  if (!lib) {
    fprintf(stderr, "%s\n", dlerror());
    return 1;
  }
  const emumd2600_plugin_entry_t entry =
      (emumd2600_plugin_entry_t)dlsym(lib, EMUMD2600_PLUGIN_ENTRY);
  s_plugin = entry ? entry() : NULL;
  if (!s_plugin || s_plugin->abi != EMUMD2600_PLUGIN_ABI) {
    fprintf(stderr, "%s: not a plugin\n", argv[1]);
    return 1;
  }
  emumd2600_host_t host = {.abi = EMUMD2600_PLUGIN_ABI, .sd_dir = "/tmp", .options = "",
                                 .clock_hz = 1182298, .seed = 1, .log = host_log,
                                 .end_run = host_end_run};

  CHECK(s_plugin->power_on(&host, s_cycle) == 0);
  expect(1, 1, 0);

  /* A reboot: fresh RAM; scratch and flash carry on. */
  const unsigned noise = variable("s_kept[0]"), more = variable("s_kept[1]");
  CHECK(noise != 0 && more != 0 && noise != more);
  reboot();
  expect(2, 2, 1);
  CHECK(variable("s_kept[0]") == noise + 1 && variable("s_kept[1]") == more);
  reboot();
  expect(3, 3, 1);
  CHECK(variable("s_kept[0]") == noise + 2);

  /* A power cycle: fresh RAM and scratch; flash carries on. */
  s_plugin->power_off();
  CHECK(s_plugin->power_on(&host, s_cycle) == 0);
  expect(1, 4, 0);
  CHECK(variable("s_kept[0]") == noise); /* the same seed */
  s_plugin->power_off();
  host.seed = 2;
  CHECK(s_plugin->power_on(&host, s_cycle) == 0);
  CHECK(variable("s_kept[0]") != noise);
  s_plugin->power_off();
  /* What it prints is in the log, whatever function prints it. */
  host.options = "print=1";
  s_log[0] = 0;
  CHECK(s_plugin->power_on(&host, s_cycle) == 0);
  s_plugin->power_off();
  CHECK(!strcmp(s_log, "Reboot: one 1\nReboot: two\nReboot: three\nReboot: 4\nReboot: five 5\n"
                       "Reboot: six\n"));
  /* A panic in a timer's callback right after a reboot ends the run too. */
  host.options = "panic=1";
  s_end_expected = EMUMD2600_END_FAULT;
  CHECK(s_plugin->power_on(&host, s_cycle) == 0);
  CHECK(s_ends == 1);
  s_plugin->power_off();
  /* Loaded again, as when the ROM is reloaded in a window. */
  dlclose(lib);

  if (s_fails) return 1;
  printf("reboot_test: OK\n");
  return 0;
}
