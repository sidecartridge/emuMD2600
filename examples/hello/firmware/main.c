/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * main.c - the example firmware: a board's whole app, which serves a small
 * 2600 program and does a little of all that an app does.
 *
 *   - It serves the PAL or the NTSC program, as Booster's setting says.
 *   - SELECT changes the colour behind the word.
 *   - UP restarts the board under the running console. The 6507 is asked to
 *     leave the cartridge first, and a word in RAM that the restart does not
 *     clear brings the colour back.
 *   - DOWN does the same to go to Booster. Like every app, it looks at each start
 *     whether Booster is to run instead.
 *   - The EMUL LED is lit while the program is served.
 */
#include <stdio.h>
#include <string.h>

#include "hardware/gpio.h"
#include "hardware/regs/addressmap.h"
#include "hardware/watchdog.h"
#include "hello_rom.h"
#include "mdfw.h" /* poweronHostJump() */
#include "pico/stdlib.h"
#include "romemul.h"
#include "settings.h"

/* The board's pins; a button gives a high while it is pressed. */
#define SELECT_GPIO 1u
#define EMUL_LED_GPIO 4u
#define UP_GPIO 22u
#define DOWN_GPIO 31u

/* Shared with the 2600 program: rom/hello.asm says what each is. */
#define FRAME_MARK 0xE10u
#define LEFT_MARK 0xE20u
#define COLOUR_AT 0xF00u
#define LEAVE_AT 0xF01u
#define WAIT_AT 0xF02u

#define DEBOUNCE_MS 20u
#define COLOURS 4u
static const uint8_t s_pal[COLOURS] = {0xB4, 0x54, 0x64, 0x24};
static const uint8_t s_ntsc[COLOURS] = {0x84, 0xC4, 0x44, 0x14};

static uint8_t s_rom[ROM_SIZE] __attribute__((aligned(ROM_SIZE)));

/* Kept by the watchdog's restart. A power-on leaves noise in it, so it has a
 * mark. */
#define KEPT_MARK 0x48454C4Fu
typedef struct {
  uint32_t mark, colour;
} kept_t;
static kept_t __uninitialized_ram(s_kept);

/* In a scratch register, which the watchdog's restart keeps too: this start is
 * to go to Booster. */
#define TO_BOOSTER_SCRATCH 1
#define TO_BOOSTER 0x424F4F53u
#define BOOSTER_OFFSET 0x800000u /* in the flash: its stack and its entry */

/* For a run's report (mdfw.ini). */
static uint32_t s_frames, s_presses, s_colour;
static bool s_ntsc_console, s_restarted;

typedef struct {
  uint32_t gpio, changed_ms;
  bool level, pressed;
} button_t;

/* One that is already held is no press: UP still is, after its restart. */
static void button_init(button_t *b, uint32_t gpio) {
  gpio_init(gpio);
  gpio_pull_down(gpio);
  sleep_us(10); /* the pull-down against the pin's capacitance */
  const bool held = gpio_get(gpio);
  *b = (button_t){.gpio = gpio, .level = held, .pressed = held};
}

/* True once a press, when it has lasted long enough to be one. */
static bool button_press(button_t *b) {
  const uint32_t now = to_ms_since_boot(get_absolute_time());
  const bool level = gpio_get(b->gpio);
  if (level != b->level) {
    b->level = level;
    b->changed_ms = now;
  }
  if (level == b->pressed || now - b->changed_ms < DEBOUNCE_MS) return false;
  b->pressed = level;
  return level;
}

/* Booster is for who holds SELECT at power-on, for who asked with DOWN, and for
 * when its settings do not say that this app is the one to run. */
static bool booster_wanted(void) {
  gpio_init(SELECT_GPIO);
  gpio_pull_down(SELECT_GPIO);
  sleep_us(10);
  /* Cleared with SELECT held too, or the next launch would go to Booster. */
  const bool asked = watchdog_hw->scratch[TO_BOOSTER_SCRATCH] == TO_BOOSTER;
  watchdog_hw->scratch[TO_BOOSTER_SCRATCH] = 0;
  if (gpio_get(SELECT_GPIO)) return true;
  const char *app = settings_get("BOOT_FEATURE");
  return asked || !app || strcmp(app, APP_UUID) != 0;
}

/* Returns if the flash has no Booster: then the app runs. */
static void booster_enter(void) {
  const uint32_t *booster = (const uint32_t *)(XIP_BASE + BOOSTER_OFFSET);
  if (booster[0] == UINT32_MAX) return;
  poweronHostJump(booster[0], booster[1]); /* a computer's; a board sets the stack and jumps */
}

int main(void) {
  if (booster_wanted()) booster_enter();
  stdio_init_all();
  gpio_init(EMUL_LED_GPIO);
  gpio_set_dir(EMUL_LED_GPIO, GPIO_OUT);
  button_t select, up, down;
  button_init(&select, SELECT_GPIO);
  button_init(&up, UP_GPIO);
  button_init(&down, DOWN_GPIO);

  if (s_kept.mark == KEPT_MARK && s_kept.colour < COLOURS) {
    s_restarted = true;
    s_colour = s_kept.colour;
  }
  s_kept.mark = 0;

  const char *tv = settings_get("TV_STANDARD");
  s_ntsc_console = tv && strcmp(tv, "NTSC") == 0;
  const uint8_t *colours = s_ntsc_console ? s_ntsc : s_pal;
  memcpy(s_rom, s_ntsc_console ? rom_ntsc : rom_pal, ROM_SIZE);
  s_rom[COLOUR_AT] = colours[s_colour];
#ifdef HELLO_SHORT_WAIT
  s_rom[WAIT_AT] = 4; /* too short: the 6507 is back before the board is */
#endif
  if (!romemul_start(s_rom)) panic("the ROM is not served");
  gpio_put(EMUL_LED_GPIO, 1);
  printf("serving the %s program, colour %u\n", s_ntsc_console ? "NTSC" : "PAL",
         (unsigned)s_colour);

  const int frame = romemul_watchStart(FRAME_MARK);
  const int left = romemul_watchStart(LEFT_MARK);
  for (;;) {
    s_frames += romemul_watchTake(frame);
    if (button_press(&select)) {
      s_presses++;
      s_colour = (s_colour + 1u) % COLOURS;
      s_rom[COLOUR_AT] = colours[s_colour];
    }
    if (button_press(&up)) s_rom[LEAVE_AT] = 1;
    if (button_press(&down)) {
      watchdog_hw->scratch[TO_BOOSTER_SCRATCH] = TO_BOOSTER;
      s_rom[LEAVE_AT] = 1;
    }
    if (romemul_watchTake(left)) {
      s_kept.colour = s_colour;
      s_kept.mark = KEPT_MARK;
      watchdog_reboot(0, 0, 0);
    }
  }
}
