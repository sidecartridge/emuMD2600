/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: mdfw.h
 * Description: The firmware side of emuMD2600. An Atari 2600 Multi-device
 *              firmware built as a .mdfw is its own C sources, a small glue
 *              file that defines `mdfw_app` below, and this runtime, which
 *              stands in for the board (Pico SDK, flash, FatFs, the
 *              cartridge bus). `mdfw build` puts them together; see
 *              docs/GUIDE.md.
 */

#ifndef MDFW_H
#define MDFW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* What the glue file defines                                           */
/* ------------------------------------------------------------------ */

typedef struct {
  const char *name;    /* shown in the emulator's log */
  const char *version; /* e.g. "v1.2.3" */

  /* Power on: what the firmware's main() does once the hardware is set
   * up. Return 0 on success. */
  int (*init)(void);

  /* One pass of the firmware's main loop. Return true if it did some work;
   * the runtime then calls it again (until it returns false). */
  bool (*poll)(void);

  /* Optional: after every poll that did work (for test hooks, dumps). */
  void (*after_poll)(void);

  /* Optional: power off. */
  void (*shutdown)(void);

  /* Optional, for a firmware whose main() never returns: the rest of
   * main() after init. All of them are core 0, on a thread that takes turns
   * with the 6507 (runtime/turns.h). poll, if also given, then runs as an
   * interrupt would, and cannot wait. */
  void (*main)(void);
} mdfw_app_t;

extern const mdfw_app_t mdfw_app;

/* ------------------------------------------------------------------ */
/* Storage                                                              */
/* ------------------------------------------------------------------ */

/* The board's 16 MB flash, mapped at XIP_BASE. Erased (0xFF) at the first
 * power-on, kept across cold resets, loaded from a file with
 * -O flash=<file>, and saved to it with -O flash_save=1. flash_range_erase/program (Pico SDK)
 * work on it with the real alignment rules. */
#define MDFW_FLASH_BYTES (16u * 1024u * 1024u)
extern uint8_t mdfw_flash[MDFW_FLASH_BYTES];
#define MDFW_FLASH_BOOSTER 0x800000u  /* Booster's code */
#define MDFW_FLASH_SETTINGS 0xFFF000u /* the global settings Booster keeps */

/* The microSD card: the host folder given with --sd (FatFs calls resolve
 * paths inside it, ignoring case like FAT does). Empty if there is no card. */
const char *mdfw_sd_root(void);

/* ------------------------------------------------------------------ */
/* Options, logging, time                                               */
/* ------------------------------------------------------------------ */

/* -O key=value; NULL / `def` if not given. The text is there until the next
 * call of either. */
const char *mdfw_option(const char *key);
int mdfw_option_int(const char *key, int def);

/* An app that jumps to Booster calls it in a build for a computer: Booster's
 * image starts, or the run ends there if there is none (mdfw run --booster). */
void poweronHostJump(uint32_t stackTop, uint32_t resetHandler) __attribute__((noreturn));

/* mdfw.ini's uuid; in Booster's image, that of the app it was given with. */
const char *mdfw_app_uuid(void);

bool mdfw_verbose(void);
/* To the emulator's log, prefixed with the firmware name. */
void mdfw_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* The same, only with -V (what DPRINTF maps to). */
void mdfw_debug(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Emulated microseconds since the board's last start, as its timer has them:
 * the 6507's cycles. */
uint64_t mdfw_time_us(void);

/* The firmware's variables a run reports, which mdfw makes from mdfw.ini's
 * [variables]: a list of tables, ended by NULL. */
#include "emumd2600_plugin.h"
extern const emumd2600_variable_t *const mdfw_variable_tables[];

#ifdef __cplusplus
}
#endif

#endif /* MDFW_H */
