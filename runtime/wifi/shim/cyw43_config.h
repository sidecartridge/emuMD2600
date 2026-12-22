/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The CYW43 driver's configuration, for the DHCP server that MicroPython and
 * the Pico SDK's examples share: it needs the time, in milliseconds. */
#ifndef MDFW_SHIM_CYW43_CONFIG_H
#define MDFW_SHIM_CYW43_CONFIG_H
#include "pico/time.h"
static inline uint32_t cyw43_hal_ticks_ms(void) { return to_ms_since_boot(get_absolute_time()); }
#endif
