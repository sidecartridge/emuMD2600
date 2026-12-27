/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: handover.c
 * Description: The wait for a hand-over, for a firmware that has a
 *              handover.h: the model of its handover_waitTrigger(), which
 *              looks at the port's pins for the read by which the 6507 says
 *              that it has left the cartridge. As on the board it takes none
 *              of the engine's watchers, sees only what is on the port while
 *              it waits, and keeps core 0's interrupts for after it. A cycle
 *              at the address is enough: how long it holds is not modelled.
 */
#include "durations.h"
#include "engine.h"
#include "pico.h"
#include "turns.h"

#ifdef MDFW_HANDOVER_TRIGGER /* A0-A11, from the firmware's handover.h (mdfw) */

#define CE 0x1000u

static bool on_trigger(void *arg) {
  (void)arg;
  return mdfw_engine_addr() == (CE | MDFW_HANDOVER_TRIGGER);
}

bool handover_waitTrigger(uint32_t waitUs) {
  if (!waitUs) return false; /* mdfw_wait() would look once */
  const uint32_t interrupts = save_and_disable_interrupts();
  if (waitUs) mdfw_time_settle();
  const bool seen = mdfw_wait(on_trigger, NULL, mdfw_cycle_of_us(mdfw_time_us() + waitUs));
  restore_interrupts(interrupts);
  return seen;
}

#endif
