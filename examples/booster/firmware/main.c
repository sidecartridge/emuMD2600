/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * main.c - a stand-in for Booster, for the tests of an app that goes to it and
 * comes back. It is not Booster: it has one screen and no card, no network and
 * no list, and copies no app to the flash. What it does is what an app can see:
 *
 *   - It sets BOOT_FEATURE to BOOSTER when it starts: no app is chosen.
 *   - UP launches the app, or the option launch=MS does, that long after each
 *     start: BOOT_FEATURE is the app's uuid, the 6507 leaves the cartridge, and
 *     the board restarts.
 *
 * Options of a run (-O): launch=MS; app=UUID, to launch another; and wait=N, how
 * long the 6507 stays away (rom/hello.asm's $FF02): 4 is too short.
 */
#include <stdio.h>
#include <string.h>

#include "hardware/flash.h"
#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include "booster_rom.h"
#include "mdfw.h"
#include "pico/stdlib.h"
#include "romemul.h"
#include "settings.h"

#define UP_GPIO 22u
#define DEBOUNCE_MS 20u

/* As ../hello/rom/hello.asm has them. */
#define FRAME_MARK 0xE10u
#define LEFT_MARK 0xE20u
#define COLOUR_AT 0xF00u
#define LEAVE_AT 0xF01u
#define WAIT_AT 0xF02u

static uint8_t s_rom[ROM_SIZE] __attribute__((aligned(ROM_SIZE)));

/* It writes its own mark, and never finds it: the app had this RAM between. */
#define KEPT_MARK 0x53544159u
static uint32_t __uninitialized_ram(s_kept);

/* For a run's report. */
static uint32_t s_frames;
static char s_found[37]; /* BOOT_FEATURE as it started */
static bool s_noise, s_launching;

#define SETTINGS_OFFSET 0xFFF000u
#define ENTRY_BYTES 127
#define TYPE_AT 30
#define VALUE_AT 31
#define VALUE_BYTES 96

/* The sector is written whole. The setting is changed, or added after the last. */
static void boot_feature_set(const char *value) {
  static uint8_t sector[FLASH_SECTOR_SIZE];
  memcpy(sector, (const uint8_t *)XIP_BASE + SETTINGS_OFFSET, sizeof(sector));
  char *entry = (char *)sector;
  if (strcmp(entry, "MAGICVERSION") != 0) {
    memset(sector, 0xFF, sizeof(sector));
    memset(entry, 0, ENTRY_BYTES);
    strcpy(entry, "MAGICVERSION");
    strcpy(entry + VALUE_AT, "305397761");
  }
  for (unsigned n = 1; n < FLASH_SECTOR_SIZE / ENTRY_BYTES; n++) {
    entry += ENTRY_BYTES;
    const bool end = entry[0] == 0 || (unsigned char)entry[0] == 0xFF;
    if (!end && strcmp(entry, "BOOT_FEATURE") != 0) continue;
    memset(entry, 0, ENTRY_BYTES);
    strcpy(entry, "BOOT_FEATURE");
    entry[TYPE_AT] = 1; /* a text */
    snprintf(entry + VALUE_AT, VALUE_BYTES, "%s", value);
    break;
  }
  flash_range_erase(SETTINGS_OFFSET, FLASH_SECTOR_SIZE);
  flash_range_program(SETTINGS_OFFSET, sector, sizeof(sector));
}

int main(void) {
  stdio_init_all();
  gpio_init(UP_GPIO);
  gpio_pull_down(UP_GPIO);
  s_noise = s_kept != KEPT_MARK;
  s_kept = KEPT_MARK;

  const char *app = settings_get("BOOT_FEATURE");
  snprintf(s_found, sizeof(s_found), "%s", app ? app : "");
  boot_feature_set("BOOSTER");

  const char *tv = settings_get("TV_STANDARD");
  const bool ntsc = tv && strcmp(tv, "NTSC") == 0;
  memcpy(s_rom, ntsc ? rom_ntsc : rom_pal, ROM_SIZE);
  s_rom[COLOUR_AT] = 0x04; /* grey in both */
  s_rom[WAIT_AT] = (uint8_t)mdfw_option_int("wait", s_rom[WAIT_AT]);
  if (!romemul_start(s_rom)) panic("the ROM is not served");
  printf("the stand-in for Booster is served\n");

  const int frame = romemul_watchStart(FRAME_MARK);
  const int left = romemul_watchStart(LEFT_MARK);
  const int launch = mdfw_option_int("launch", -1);
  bool up = gpio_get(UP_GPIO); /* one that is held already is no press */
  uint32_t up_since = 0;
  for (;;) {
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    s_frames += romemul_watchTake(frame);
    if (!gpio_get(UP_GPIO)) {
      up = false;
      up_since = now;
    }
    const bool pressed = !up && now - up_since >= DEBOUNCE_MS;
    if (!s_launching && (pressed || (launch >= 0 && now >= (uint32_t)launch))) {
      s_launching = true;
      const char *other = mdfw_option("app");
      boot_feature_set(other ? other : mdfw_app_uuid());
      s_rom[LEAVE_AT] = 1;
    }
    if (romemul_watchTake(left)) watchdog_reboot(0, 0, 0);
  }
}
