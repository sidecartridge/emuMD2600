/* Copyright (C) 2026 Neil Rackett
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The card driver's (carlk3's no-OS-FatFS-SD-SDIO-SPI-RPi-Pico) sd_card.h:
 * there is no driver, as the card is FatFs on a folder (ff.h). What code
 * beside FatFs looks at has the driver's names, and sd_get_by_num() says that
 * there is no card, unless the firmware has its own. */
#ifndef MDFW_SHIM_SD_CARD_H
#define MDFW_SHIM_SD_CARD_H
#include "ff.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct spi_t {
  spi_inst_t *hw_inst;
  uint baud_rate;
} spi_t;
typedef struct sd_spi_if_t {
  spi_t *spi;
} sd_spi_if_t;
typedef struct sd_card_t {
  sd_spi_if_t *spi_if_p;
} sd_card_t;
size_t sd_get_num(void);
sd_card_t *sd_get_by_num(size_t num);
static inline bool sd_init_driver(void) { return true; }
#ifdef __cplusplus
}
#endif
#endif
