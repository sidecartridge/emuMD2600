/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: cart.c
 * Description: A firmware whose cartridge has eight banks (F4) and a command
 *              channel, for tests/cart_test.py: cart.asm is its 2600 program.
 *              Its banks.h, channel.h and romemul.h are those of tests/banks.
 *              With CART_ALONE there is one bank, and core 1 has the
 *              channel's own loop.
 *
 * Options: wrong=1   bank 3 has another's number: the program must see it
 *          deaf=1    no byte is answered: the same
 *          two=1     with each answer another byte that the program reads
 *                    changes, and not what it does with it
 *          rest=MS   it does not serve until then
 */
#include <stdint.h>
#include <string.h>

#include "banks.h"
#include "cart_rom.h"
#include "channel.h"
#include "mdfw.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "romemul.h"

#define BANKS 8u
#define COMPLEMENT_AT 0x800u
#define NUMBER_AT 0xFE0u
#define ANSWER_AT 0xFE1u
#define COUNT_AT 0xFE2u
#define HOTSPOT_READS_AT 0xFE3u
#define HOTSPOTS_AT 0xFF4u

static RomemulEntry s_banks[BANKS][ROMEMUL_ROM_SIZE] __attribute__((aligned(8192)));

/* For the report. */
static uint32_t s_sent, s_gaps, s_inputs, s_works;
static uint8_t s_swcha, s_fire, s_swchb;

/* With the drive mask, bits 8-15 say which pins are driven. */
static RomemulEntry entry(uint8_t byte) {
#ifdef VCSROM_MASK
  return (RomemulEntry)(0xFF00u | byte);
#else
  return byte;
#endif
}

static void fill(const uint8_t *rom) {
  for (uint32_t b = 0; b < BANKS; b++) {
    for (uint32_t i = 0; i < ROMEMUL_ROM_SIZE; i++) s_banks[b][i] = entry(rom[i]);
    for (uint32_t h = 0; h < BANKS; h++) s_banks[b][HOTSPOTS_AT + h] = 0; /* not driven */
#ifdef VCSROM_MASK
    s_banks[b][HOTSPOT_READS_AT] = entry(0xFF); /* the bus keeps the address's high byte */
#else
    s_banks[b][HOTSPOT_READS_AT] = 0;
#endif
    const uint8_t number = (uint8_t)(b == 3 && mdfw_option_int("wrong", 0) ? 4 : b);
    s_banks[b][NUMBER_AT] = entry(number);
    s_banks[b][COMPLEMENT_AT] = entry((uint8_t)~number);
#ifdef CART_ALONE
    s_banks[b][COUNT_AT] = entry(0);
#else
    s_banks[b][COUNT_AT] = entry(BANKS);
#endif
  }
}

/* A byte that the 6507 sent: 0xDxx, or 0xAxx in the inputs' window. */
static void take(uint16_t at) {
  static uint8_t last, window[3];
  static unsigned filled;
  const uint8_t byte = (uint8_t)at;
  if (at >> 8 == 0xA) {
    if (filled == 3) return;
    window[filled++] = byte;
    if (filled < 3) return;
    s_swcha = window[0];
    s_fire = window[1];
    s_swchb = window[2];
    s_inputs++;
    return;
  }
  filled = 0;
  s_sent++;
  if (byte != (uint8_t)(last + 1)) s_gaps++;
  last = byte;
  if (mdfw_option_int("deaf", 0)) return;
  const bool two = mdfw_option_int("two", 0);
  for (uint32_t b = 0; b < BANKS; b++) {
    s_banks[b][ANSWER_AT] = entry(byte ^ 0x5A);
    if (two) s_banks[b][COUNT_AT] = entry(BANKS + (byte & 1u));
  }
}

#ifndef CART_ALONE
static const BankScheme s_f4 = {
    .name = "F4", .banks = BANKS, .first = HOTSPOTS_AT, .groupBits = 2, .groups = 2};
static void work(void) { s_works++; }
#endif

int main(void) {
  stdio_init_all();
  const char *tv = mdfw_option("tv");
  fill(tv && strcmp(tv, "ntsc") == 0 ? rom_ntsc : rom_pal);
  sleep_ms((uint32_t)mdfw_option_int("rest", 0));
  if (!romemul_start(s_banks[0])) panic("the ROM is not served");
#ifdef CART_ALONE
  multicore_launch_core1(channel_loop);
#else
  banks_setPageWork(work);
  if (!banks_start(s_banks, &s_f4)) panic("the banks do not switch");
#endif
  uint32_t taken = 0;
  for (;;) {
    while (taken != channel_count) take(channel_bytes[taken++ % 256u]);
    tight_loop_contents();
  }
}
