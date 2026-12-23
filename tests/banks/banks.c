/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* banks.c - a firmware's, for banks_test: built as mdfw builds one, its
 * functions give way to the runtime's. */
#include "banks.h"

#include <stdlib.h>
#include <string.h>

#include "hardware/pio.h"
#include "romemul.h"

volatile BankStats vcsromBanks;
volatile PageWorkStats vcsromPageWork;
volatile ScStats vcsromSuperchip;
volatile DpcStats vcsromDpc;

/* These two are the firmware's own. */
static uint8_t s_display[4096];
void banks_setDisplay(const uint8_t *data) { memcpy(s_display, data, sizeof(s_display)); }
const uint8_t *banks_dpcDisplay(void) { return s_display; }

bool banks_start(const void *banks, const BankScheme *scheme) {
  (void)banks;
  while (pio2->fstat & 1u << PIO_FSTAT_RXEMPTY_LSB) {
  }
  if (romemul_hotspotGroupStart(scheme->first, scheme->groupBits) < 0) abort();
  return false;
}
void banks_setPageWork(BanksPageWork work) {
  (void)work;
  abort();
}
