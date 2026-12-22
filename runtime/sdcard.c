/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: sdcard.c
 * Description: What a firmware may ask of the microSD card's driver and its
 *              SPI, beside FatFs (fatfs.c): there is neither.
 */
#include "hardware/spi.h"
#include "sd_card.h"
#include "sd_timeouts.h"

spi_inst_t mdfw_spi[2];
uint spi_set_baudrate(spi_inst_t *spi, uint baudrate) { return spi->baudrate = baudrate; }

__attribute__((weak)) size_t sd_get_num(void) { return 0; }
__attribute__((weak)) sd_card_t *sd_get_by_num(size_t num) {
  (void)num;
  return NULL;
}
__attribute__((weak)) sd_timeouts_t sd_timeouts;
