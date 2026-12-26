/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: image.h
 * Description: Two images on one board, as its flash has them: an app's
 *              .mdfw, which the emulator loads, and Booster's, which the app's
 *              runtime loads (the option booster=FILE). Each has a runtime of
 *              its own, and this is what one asks of the other's.
 *
 *              Every start of the board is the app's. Booster starts only when
 *              the app jumps to it (poweronHostJump()), in the same cycle, and
 *              its reboot starts the app. What goes from one to the other is
 *              the flash and mdfw_board_t (runtime.h); never the RAM.
 */
#ifndef MDFW_IMAGE_H
#define MDFW_IMAGE_H

#include "runtime.h"

/* Bumped on any change to this structure or to mdfw_board_t. */
#define MDFW_IMAGE_VERSION 2

typedef struct {
  uint32_t version; /* first, always */
  const emumd2600_variable_t *variables; /* mdfw.ini's */
  uint8_t *flash;
  void (*load)(void); /* once, before anything */
  /* It starts after the other image, with its flash already there. */
  void (*start)(const emumd2600_host_t *host, mdfw_board_t *board);
  /* These two return false when the other image is to go on from there. Until
   * it serves, with no 6507; rc is what its init() returned: */
  bool (*alone)(int *rc);
  /* A bus cycle: */
  bool (*bus)(const emumd2600_cycle_t *c, emumd2600_answer_t *answer);
  void (*stop)(void);
} mdfw_image_t;

#define MDFW_IMAGE_ENTRY "mdfw_image_v1"
typedef const mdfw_image_t *(*mdfw_image_entry_t)(void);
const mdfw_image_t *mdfw_image_v1(void);

#endif
