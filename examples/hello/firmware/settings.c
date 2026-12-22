/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * settings.c - reads them in place. An entry has 127 bytes: the key in 30,
 * its type in one, the value as a text in 96. The first one marks the sector.
 */
#include "settings.h"

#include <string.h>

#include "hardware/flash.h"
#include "hardware/regs/addressmap.h"

#define SETTINGS_OFFSET 0xFFF000u /* the last 4 KB of 16 MB */
#define ENTRY_BYTES 127
#define KEY_BYTES 30
#define VALUE_AT 31
#define MARK "305397761"

const char *settings_get(const char *key) {
  /* Through XIP_BASE, never 0x10000000: on a computer the flash is elsewhere. */
  const char *entry = (const char *)(XIP_BASE + SETTINGS_OFFSET);
  if (strcmp(entry, "MAGICVERSION") != 0 || strcmp(entry + VALUE_AT, MARK) != 0) return NULL;
  for (unsigned n = 1; n < FLASH_SECTOR_SIZE / ENTRY_BYTES; n++) {
    entry += ENTRY_BYTES;
    if (entry[0] == 0 || (unsigned char)entry[0] == 0xFF) return NULL;
    if (strncmp(entry, key, KEY_BYTES) == 0) return entry + VALUE_AT;
  }
  return NULL;
}
