/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Host stand-in for hardware/structs/m33.h: the cycle counter, in clk_sys
 * cycles of emulated time. */
#ifndef MDFW_SHIM_STRUCTS_M33_H
#define MDFW_SHIM_STRUCTS_M33_H
#include "pico.h"
typedef struct {
  volatile uint32_t demcr, dwt_ctrl, dwt_cyccnt;
} mdfw_m33_hw_t;
mdfw_m33_hw_t *mdfw_m33_hw(void);
#define m33_hw mdfw_m33_hw()
#endif
