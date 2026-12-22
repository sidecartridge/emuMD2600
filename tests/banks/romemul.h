/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* romemul.h - the bus engine's, for banks_test: with VCSROM_MASK an entry has
 * the byte and the pins that are driven. */
#ifndef ROMEMUL_H
#define ROMEMUL_H
#include <stdbool.h>
#include <stdint.h>
#define ROMEMUL_ROM_SIZE 4096
#if defined(VCSROM_MASK) && VCSROM_MASK
typedef uint16_t RomemulEntry;
#else
typedef uint8_t RomemulEntry;
#endif
bool romemul_start(const RomemulEntry *rom);
int romemul_hotspotGroupStart(uint32_t first, uint32_t bits);
#endif
