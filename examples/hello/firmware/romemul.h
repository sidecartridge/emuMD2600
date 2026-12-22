/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * romemul.h - what the example uses of the 2600 board's bus engine. On a
 * computer emuMD2600 is the engine; on the board it is a firmware's own.
 */
#ifndef ROMEMUL_H
#define ROMEMUL_H

#include <stdbool.h>
#include <stdint.h>

#define ROM_SIZE 4096u

/* Serve the 4 KB at `rom`, which are aligned to their size. The firmware may
 * change them while they are served. */
bool romemul_start(const uint8_t *rom);

/* Count the 6507's reads of an offset; take says how many since the last. */
int romemul_watchStart(uint32_t offset);
uint32_t romemul_watchTake(int watch);

#endif
