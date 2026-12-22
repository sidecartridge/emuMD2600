/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: commemul.c
 * Description: The SidecarTridge template's ROM3 API (commemul.h, a DMA
 *              ring of ROM3 address samples) on the runtime's ring, plus
 *              the interrupt hook MD/ROTT added and MD/DOOM's
 *              commemul_scan. Firmwares built on the template call these
 *              unchanged; leave their own commemul.c (PIO and DMA set-up)
 *              out of the .mdfw build.
 */

#include "pico.h"
#include "runtime.h"

typedef void (*CommEmulSampleCallback)(uint16_t sample);

/* There is no ROM3 on this console: nothing ever arrives. The calls are here
 * for the Atari ST firmwares in examples/ to build. */
uint16_t *mdfw_rom4(void) { return mdfw_rom_in_ram; }
void mdfw_rom4_load(const uint16_t *words, size_t count) {
  if (count > MDFW_ROM4_WORDS) count = MDFW_ROM4_WORDS;
  memcpy(mdfw_rom_in_ram, words, count * sizeof(uint16_t));
}
void mdfw_rom3_set_irq(void (*handler)(void)) { (void)handler; }
bool mdfw_rom3_pop(uint16_t *sample) {
  (void)sample;
  return false;
}
bool mdfw_rom3_peek(uint32_t *cursor, uint16_t *sample) {
  (void)cursor;
  (void)sample;
  return false;
}
uint32_t mdfw_rom3_dropped(void) { return 0; }

int commemul_init(void) { return 0; }

/* An empty ring is usually a firmware waiting for the ST: let the other
 * threads run, and a firmware thread be stopped. */
void commemul_poll(CommEmulSampleCallback callback) {
  uint16_t sample;
  bool any = false;
  while (mdfw_rom3_pop(&sample)) {
    callback(sample);
    any = true;
  }
  if (!any) tight_loop_contents();
}

void commemul_set_irq_handler(irq_handler_t handler) { mdfw_rom3_set_irq(handler); }

void commemul_irq_ack(void) {}

/* MD/DOOM's addition, since in other firmwares: has a read of
 * `window_hi` (the high byte of its low 16 address bits) arrived since
 * *cursor, without taking anything from the ring? For a timer callback
 * watching for one kind of read while the main loop drains the ring. */
bool commemul_scan(uint32_t *cursor, uint16_t window_hi) {
  uint16_t sample;
  bool seen = false;
  while (mdfw_rom3_peek(cursor, &sample)) {
    if ((sample & 0xFF00u) == window_hi) seen = true;
  }
  return seen;
}
