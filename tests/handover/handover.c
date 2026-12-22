/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: handover.c
 * Description: A firmware's own wait, that reads the pins' registers. It must
 *              give way to the runtime's: here its core would stop.
 */
#include "handover.h"

#include "hardware/structs/sio.h"

bool handover_waitTrigger(uint32_t waitUs) {
  (void)waitUs;
  while (sio_hw->gpio_in != HANDOVER_TRIGGER_ADDR) {
  }
  return true;
}
