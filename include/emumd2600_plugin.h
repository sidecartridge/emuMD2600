/*
 * Copyright (C) 2026 Neil Rackett
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * File: emumd2600_plugin.h
 * Description: The interface between an emulator (the fork of Stella) and
 *              an Atari 2600 Multi-device firmware built for the host as a
 *              .mdfw plugin (a shared library).
 *
 * The emulator loads the plugin, calls its entry point once, and from then
 * on calls it on every bus cycle of the 6507, reads and writes, as the
 * cartridge port shows them: 13 address lines and the data bus. The board
 * answers with the bits it drives. There is no line for the clock, nor for
 * read or write.
 *
 * GPL-2.0-or-later so that it can be built into Stella. Both sides include
 * this same file: emuMD2600's include/emumd2600_plugin.h, and its copy in
 * the fork's src/emucore, which build-stella.sh checks are the same. From
 * EmuMD's include/emumd_plugin.h (github.com/neilrackett/emumd at b2d60ff).
 */

#ifndef EMUMD2600_PLUGIN_H
#define EMUMD2600_PLUGIN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped on any incompatible change to what follows. */
#define EMUMD2600_PLUGIN_ABI 2

/* The symbol every plugin exports: const emumd2600_plugin_t *emumd2600_plugin_v1(void) */
#define EMUMD2600_PLUGIN_ENTRY "emumd2600_plugin_v1"

/* Why the board ended a run: end_run()'s code, and the exit status of a run
 * with no window. */
#define EMUMD2600_END_BOOSTER 10    /* it jumped to Booster */
#define EMUMD2600_END_CONTENTION 11 /* it drove the bus during a write */
#define EMUMD2600_END_FAULT 12      /* the firmware failed: a panic, a race */
#define EMUMD2600_END_POWER_CUT 13  /* the run asked for it, at a flash write */

/* What the emulator gives the firmware at power-on. */
typedef struct {
  uint32_t abi;        /* EMUMD2600_PLUGIN_ABI */
  const char *sd_dir;  /* host folder standing in for the microSD card; NULL: no card */
  const char *options; /* the user's key=value options, one per line */
  int verbose;         /* show the firmware's debug output */
  uint32_t clock_hz;   /* the 6507's: 1182298 for PAL, 1193182 for NTSC */
  uint32_t seed;       /* of the run's random numbers, never 0 */
  /* The emulator's log; one line of text, no trailing newline needed. */
  void (*log)(const char *line);
  /* End the run, from any thread. It returns; the emulator stops when the bus
   * call in progress, or the next one, has been answered. Only the first call
   * counts. The code is one of the above, or the firmware's own from 16 to 99. */
  void (*end_run)(int code, const char *why);
} emumd2600_host_t;

/* One bus cycle, as the console leaves it. */
typedef struct {
  uint64_t cycle; /* 6507 cycles since the emulator started the console. Grows
                   * by at least 1 each call; by more after a WSYNC, which stops
                   * the 6507 with a read on the bus */
  uint16_t addr;  /* A0-A12 */
  uint8_t data;   /* the data bus if the board drives nothing */
  uint8_t write;  /* for diagnostics only: the board has no such line */
} emumd2600_cycle_t;

/* What the board does to the data bus in that cycle. The 6507 reads
 * (data & drive) | (cycle.data & ~drive). In a write the 6507 drives the bus
 * too, and the board can only pull its ones low: the console gets
 * cycle.data & (data | ~drive). */
typedef struct {
  uint8_t data;
  uint8_t drive; /* the bits it drives: 0 = none, 0xFF = all */
} emumd2600_answer_t;

/* A variable of the firmware: a report shows it, and a run's script may write
 * it, between bus calls. */
typedef struct {
  const char *name;
  const volatile void *at;
  uint32_t size; /* bytes */
} emumd2600_variable_t;

/* What the plugin gives the emulator. */
typedef struct {
  uint32_t abi;        /* EMUMD2600_PLUGIN_ABI */
  const char *name;    /* e.g. "My game" */
  const char *version; /* e.g. "v0.1.0" */

  /* Power the board on: the console was switched on. `cycle` is the number
   * the next bus call has; that call is the read of the reset vector's low
   * byte. `host` stays valid until power_off. Returns 0, or non-zero if it could
   * not start (it logs why). */
  int (*power_on)(const emumd2600_host_t *host, uint64_t cycle);
  /* Power it off. Flash contents survive. */
  void (*power_off)(void);

  /* A bus cycle. */
  emumd2600_answer_t (*bus)(const emumd2600_cycle_t *c);

  /* The variables a report shows, ended by one with no name. To be read
   * between bus calls. NULL if the plugin has none. */
  const emumd2600_variable_t *variables;
} emumd2600_plugin_t;

typedef const emumd2600_plugin_t *(*emumd2600_plugin_entry_t)(void);

/* What a plugin defines (emuMD2600's runtime does it for you). */
const emumd2600_plugin_t *emumd2600_plugin_v1(void);

#ifdef __cplusplus
}
#endif

#endif /* EMUMD2600_PLUGIN_H */
