/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* channel.c - a firmware's command channel, for channel_test. */
#include "channel.h"

#include "hardware/structs/m33.h"
#include "hardware/structs/sio.h"

volatile uint32_t channel_count, channel_short;
volatile uint16_t channel_bytes[256];

/* The first address that holds for 45 cycles (300 ns at 150 MHz). */
void channel_captureStay(uint32_t pins, uint32_t start) {
  bool kept = false;
  for (;;) {
    const uint32_t seen = sio_hw->gpio_in;
    const uint32_t at = m33_hw->dwt_cyccnt;
    if (!channel_onWindow(seen)) break;
    if (seen != pins) {
      pins = seen;
      start = at;
    } else if (!kept && at - start >= 45u) {
      channel_bytes[channel_count % 256] = pins >> 6 & 0xFFF;
      channel_count++;
      kept = true;
    }
  }
  if (!kept) channel_short++;
}

void channel_loop(void) {
  for (;;) {
    const uint32_t pins = sio_hw->gpio_in;
    if (channel_onWindow(pins)) channel_captureStay(pins, m33_hw->dwt_cyccnt);
  }
}
