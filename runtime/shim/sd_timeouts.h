/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The card driver's timeouts: kept, and nothing waits for them. */
#ifndef MDFW_SHIM_SD_TIMEOUTS_H
#define MDFW_SHIM_SD_TIMEOUTS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  uint32_t sd_command;
  unsigned sd_command_retries;
  unsigned sd_lock;
  unsigned sd_spi_read;
  unsigned sd_spi_write;
  unsigned sd_spi_write_read;
  unsigned spi_lock;
} sd_timeouts_t;
extern sd_timeouts_t sd_timeouts;
#ifdef __cplusplus
}
#endif
#endif
