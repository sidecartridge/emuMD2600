/* Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Host stand-in for hardware/pio.h: enough for a source that names a PIO's
 * registers to build. What they drive is not run here: the bus engine's
 * model (runtime/engine.c, banks.c) replaces the functions that use them, and
 * has the FIFO of a romemul_hotspotStart(), which a firmware reads itself. */
#ifndef MDFW_SHIM_HARDWARE_PIO_H
#define MDFW_SHIM_HARDWARE_PIO_H
#include "pico.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  volatile uint32_t ctrl, fstat, fdebug, flevel;
  volatile uint32_t txf[4], rxf[4];
} pio_hw_t;
typedef pio_hw_t *PIO;
extern pio_hw_t mdfw_pio_hw[3];
#define pio0 (&mdfw_pio_hw[0])
#define pio1 (&mdfw_pio_hw[1])
#define pio2 (&mdfw_pio_hw[2])
#define PIO_FSTAT_RXEMPTY_LSB 8u
bool pio_sm_is_rx_fifo_empty(PIO pio, uint sm);
uint32_t pio_sm_get(PIO pio, uint sm);
#ifdef __cplusplus
}
#endif
#endif
