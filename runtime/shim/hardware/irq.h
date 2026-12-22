/* Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Host stand-in for hardware/irq.h: only the pins' interrupt is there to
 * switch on and off (runtime/pins.c). */
#ifndef MDFW_SHIM_HARDWARE_IRQ_H
#define MDFW_SHIM_HARDWARE_IRQ_H
#include "pico.h"
#define PICO_DEFAULT_IRQ_PRIORITY 0x80
#define PICO_HIGHEST_IRQ_PRIORITY 0x00
#define PICO_LOWEST_IRQ_PRIORITY 0xc0
#define IO_IRQ_BANK0 21 /* the RP2350's */
#ifdef __cplusplus
extern "C" {
#endif
void mdfw_irq_bank0_enable(bool enabled);
/* A handler of the whole bank, or its end. */
void mdfw_irq_bank0_handler(irq_handler_t handler, bool add);
#ifdef __cplusplus
}
#endif
static inline void irq_set_enabled(uint num, bool enabled) {
  if (num == IO_IRQ_BANK0) mdfw_irq_bank0_enable(enabled);
}
static inline void irq_set_priority(uint num, uint8_t p) { (void)num; (void)p; }
static inline void irq_set_exclusive_handler(uint num, irq_handler_t h) {
  if (num == IO_IRQ_BANK0) mdfw_irq_bank0_handler(h, true);
}
static inline void irq_add_shared_handler(uint num, irq_handler_t h, uint8_t p) {
  (void)p;
  if (num == IO_IRQ_BANK0) mdfw_irq_bank0_handler(h, true);
}
static inline void irq_remove_handler(uint num, irq_handler_t h) {
  if (num == IO_IRQ_BANK0) mdfw_irq_bank0_handler(h, false);
}
static inline void irq_clear(uint num) { (void)num; }
#endif
