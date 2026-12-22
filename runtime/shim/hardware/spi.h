/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Host stand-in for hardware/spi.h. Nothing is on the SPI: the microSD card is
 * FatFs on a folder (ff.h), so a speed is remembered and nothing more. */
#ifndef MDFW_SHIM_HARDWARE_SPI_H
#define MDFW_SHIM_HARDWARE_SPI_H
#include "pico.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct spi_inst {
  uint baudrate;
} spi_inst_t;
extern spi_inst_t mdfw_spi[2];
#define spi0 (&mdfw_spi[0])
#define spi1 (&mdfw_spi[1])
uint spi_set_baudrate(spi_inst_t *spi, uint baudrate);
static inline uint spi_get_baudrate(const spi_inst_t *spi) { return spi->baudrate; }
#ifdef __cplusplus
}
#endif
#endif
