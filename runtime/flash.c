/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: flash.c
 * Description: The board's 16 MB of flash as a host array, with the Pico
 *              SDK's erase/program calls and their real rules: erase sets
 *              whole 4 KB sectors to 0xFF, programming whole 256-byte
 *              pages can only clear bits. Anything else stops the
 *              emulator, as it would misbehave on the real part.
 *              If it holds no global settings, it gets those Booster
 *              would have left: this app is the one to boot, and the
 *              console's TV standard. settings=0 leaves it without.
 */

#include "hardware/flash.h"

#include "durations.h"
#include "pico.h"
#include "runtime.h"
#include "turns.h"

/* mdfw_flash itself is in memory.c, with the template's regions marked. */
static bool s_flash_ready MDFW_KEEP;

static const char *flash_file(void) { return mdfw_option("flash"); }

/* An entry: the key, the value's type, the value as text. */
#define KEY_BYTES 30
#define VALUE_BYTES 96
typedef struct {
  char key[KEY_BYTES];
  uint8_t type; /* 0 a number, 1 a text */
  char value[VALUE_BYTES];
} setting_t;
_Static_assert(sizeof(setting_t) == 127, "Booster's settings have 127 bytes each");
#define MAGIC_KEY "MAGICVERSION"
#define MAGIC_VALUE "305397761"

static void add_setting(setting_t **at, const char *key, uint8_t type, const char *value) {
  setting_t *s = (*at)++;
  memset(s, 0, sizeof(*s));
  snprintf(s->key, sizeof(s->key), "%s", key);
  s->type = type;
  snprintf(s->value, sizeof(s->value), "%s", value);
}

static void make_settings(void) {
  setting_t *at = (setting_t *)(mdfw_flash + MDFW_FLASH_SETTINGS);
  if (!mdfw_option_int("settings", 1) || strncmp(at->key, MAGIC_KEY, KEY_BYTES) == 0) return;
  memset(at, 0xFF, FLASH_SECTOR_SIZE);
  add_setting(&at, MAGIC_KEY, 0, MAGIC_VALUE);
  if (MDFW_UUID[0]) add_setting(&at, "BOOT_FEATURE", 1, MDFW_UUID);
  add_setting(&at, "TV_STANDARD", 1, mdfw_clock_hz() > 1187000u ? "NTSC" : "PAL");
}

void mdfw_runtime_flash_given(void) { s_flash_ready = true; }

/* An app looks at them before it jumps: a stack in RAM, and an address in
 * Booster's code. They are not saved: a run without Booster has none. */
static const uint32_t s_blank[2] = {UINT32_MAX, UINT32_MAX};
static const uint32_t s_vectors[2] = {0x20082000u, 0x10800101u};
void mdfw_runtime_flash_booster(void) {
  uint8_t *at = mdfw_flash + MDFW_FLASH_BOOSTER;
  if (memcmp(at, s_blank, sizeof(s_blank)) == 0) memcpy(at, s_vectors, sizeof(s_vectors));
}

/* BOOT_FEATURE, if it is an app's: Booster has words of its own there. */
const char *mdfw_runtime_flash_boot_app(void) {
  const setting_t *at = (const setting_t *)(mdfw_flash + MDFW_FLASH_SETTINGS);
  if (strncmp(at->key, MAGIC_KEY, KEY_BYTES) != 0) return NULL;
  for (size_t i = 1; i < FLASH_SECTOR_SIZE / sizeof(*at); i++) {
    if (strncmp(at[i].key, "BOOT_FEATURE", KEY_BYTES) != 0) continue;
    const char *v = at[i].value;
    return strnlen(v, VALUE_BYTES) == 36 && v[8] == '-' ? v : NULL;
  }
  return NULL;
}

/* mdfw_board->slot: could the board start from the app's slot, at the start of
 * the flash? The .mdfw stands in for what is there, so a blank one is right
 * until something is written. After that, the RP2350's own start looks for an
 * image's mark in the first 4 KB, and without one waits in BOOTSEL. */
enum { SLOT_UNTOUCHED, SLOT_IMAGE, SLOT_NONE };
static void look_at_slot(bool written) {
  static const uint8_t mark[4] = {0xD3, 0xDE, 0xFF, 0xFF};
  bool blank = true, image = false;
  for (size_t i = 0; i < FLASH_SECTOR_SIZE; i += sizeof(mark)) {
    image |= memcmp(mdfw_flash + i, mark, sizeof(mark)) == 0;
    blank &= memcmp(mdfw_flash + i, s_blank, sizeof(mark)) == 0;
  }
  mdfw_board->slot = blank && !written ? SLOT_UNTOUCHED : image ? SLOT_IMAGE : SLOT_NONE;
}

/* flash.cut=N: the Nth write from power-on is not done, as the power goes. */
static uint32_t s_cut;
static void read_cut(void) {
  const char *text = mdfw_option("flash.cut");
  if (!text) return;
  char *end;
  const unsigned long n = strtoul(text, &end, 10);
  if (*text < '0' || *text > '9' || *end || !n || n > UINT32_MAX) {
    mdfw_runtime_fault("flash.cut=%s: the number of a flash write, from 1", text);
  }
  s_cut = (uint32_t)n;
}

/* In a shutdown() at the end of the run, which nothing can leave. */
void mdfw_runtime_flash_no_cut(void) { s_cut = 0; }

/* One sector or page more, or the end. */
static bool powered(void) {
  if (mdfw_board->flash_writes + 1u == s_cut) return false;
  mdfw_board->flash_writes++;
  return true;
}

static void written(uint32_t offs, size_t erased, size_t programmed, const char *next) {
  if (offs < FLASH_SECTOR_SIZE && erased + programmed) look_at_slot(true);
  mdfw_time_flash(offs, erased, programmed);
  if (!next) return;
  mdfw_runtime_power_cut("at flash write %u, the %s at 0x%08x, which is not done%s", (unsigned)s_cut,
                         next, (unsigned)(0x10000000u + offs + erased + programmed),
                         mdfw_board->slot == SLOT_NONE ? "; the app's slot has no image to start from" : "");
}

void mdfw_runtime_flash_power_on(void) {
  read_cut();
  if (s_flash_ready) return; /* flash keeps its contents across power-offs */
  memset(mdfw_flash, 0xFF, sizeof(mdfw_flash));
  const bool save = mdfw_option_int("flash_save", 0); /* before the path, which it would write over */
  const char *path = flash_file();
  if (save && !(path && *path)) mdfw_log("warning: flash_save has no flash=FILE to save");
  if (path && *path) {
    FILE *f = fopen(path, "rb");
    if (!f && !save) mdfw_log("warning: cannot read %s: the flash is blank", path);
    if (f) {
      const size_t n = fread(mdfw_flash, 1, sizeof(mdfw_flash), f);
      fclose(f);
      mdfw_debug("flash: %zu bytes from %s\n", n, path);
    }
  }
  look_at_slot(false);
  if (mdfw_board->slot == SLOT_NONE) {
    mdfw_log("warning: the app's slot of %s has no image: the board would wait in BOOTSEL", path);
  }
  make_settings();
  s_flash_ready = true;
}

void mdfw_runtime_flash_power_off(void) {
  /* Only if asked: the next run of a test must find the same flash. */
  if (!mdfw_option_int("flash_save", 0)) return;
  const char *path = flash_file();
  if (!path || !*path) return;
  FILE *f = fopen(path, "wb");
  if (!f) {
    mdfw_log("flash: cannot write %s", path);
    return;
  }
  uint8_t *at = mdfw_flash + MDFW_FLASH_BOOSTER;
  const bool made = memcmp(at, s_vectors, sizeof(s_vectors)) == 0;
  if (made) memcpy(at, s_blank, sizeof(s_blank));
  fwrite(mdfw_flash, 1, sizeof(mdfw_flash), f);
  if (made) memcpy(at, s_vectors, sizeof(s_vectors));
  fclose(f);
}

void flash_range_erase(uint32_t flash_offs, size_t count) {
  if ((flash_offs | count) & (FLASH_SECTOR_SIZE - 1u)) {
    panic("flash_range_erase(0x%x, 0x%zx): not whole 4 KB sectors", flash_offs,
          count);
  }
  if (flash_offs + count > MDFW_FLASH_BYTES) {
    panic("flash_range_erase(0x%x, 0x%zx): past the end of flash", flash_offs,
          count);
  }
  size_t done = 0;
  for (; done < count && powered(); done += FLASH_SECTOR_SIZE) {
    memset(mdfw_flash + flash_offs + done, 0xFF, FLASH_SECTOR_SIZE);
  }
  written(flash_offs, done, 0, done < count ? "erase of the sector" : NULL);
}

void flash_range_program(uint32_t flash_offs, const uint8_t *data,
                         size_t count) {
  if ((flash_offs | count) & (FLASH_PAGE_SIZE - 1u)) {
    panic("flash_range_program(0x%x, 0x%zx): not whole 256-byte pages",
          flash_offs, count);
  }
  if (flash_offs + count > MDFW_FLASH_BYTES) {
    panic("flash_range_program(0x%x, 0x%zx): past the end of flash",
          flash_offs, count);
  }
  size_t done = 0;
  for (; done < count && powered(); done += FLASH_PAGE_SIZE) {
    for (size_t i = done; i < done + FLASH_PAGE_SIZE; i++) mdfw_flash[flash_offs + i] &= data[i];
  }
  written(flash_offs, 0, done, done < count ? "page" : NULL);
}

void flash_get_unique_id(uint8_t *id_out) {
  static const uint8_t id[FLASH_UNIQUE_ID_SIZE_BYTES] = {'m', 'd', 'e', 'm',
                                                         'u', 0, 0, 1};
  memcpy(id_out, id, sizeof(id));
}
