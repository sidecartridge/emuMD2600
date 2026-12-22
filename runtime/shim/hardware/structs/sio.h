/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Host stand-in for hardware/structs/sio.h: a core that reads the pins here
 * and not through gpio_get_all() waits for good (runtime/pico.c). */
#ifndef MDFW_SHIM_STRUCTS_SIO_H
#define MDFW_SHIM_STRUCTS_SIO_H
#include "pico.h"
typedef struct {
  volatile uint32_t cpuid, gpio_in, gpio_hi_in;
  volatile uint32_t gpio_out, gpio_hi_out, gpio_set, gpio_hi_set, gpio_clr, gpio_hi_clr;
} mdfw_sio_hw_t;
mdfw_sio_hw_t *mdfw_sio_hw(void);
#define sio_hw mdfw_sio_hw()
#endif
