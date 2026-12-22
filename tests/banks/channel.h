/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* channel.h - a firmware's command channel, for channel_test: a read of $FDxx
 * sends xx, and of $FAxx too, as an input window. */
#ifndef CHANNEL_H
#define CHANNEL_H
#include <stdbool.h>
#include <stdint.h>

#define CHANNEL_PAGE_MASK 0x40000000u
static inline bool channel_onWindow(uint32_t pins) {
  const uint32_t page = pins >> 14 & 0xF;
  return (pins & CHANNEL_PAGE_MASK) && (page == 0xD || page == 0xA);
}
void channel_captureStay(uint32_t pins, uint32_t start);
void channel_loop(void); /* core 1's own */

extern volatile uint32_t channel_count, channel_short;
extern volatile uint16_t channel_bytes[256];
#endif
