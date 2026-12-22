/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* banks.h - a firmware's, for banks_test. */
#ifndef BANKS_H
#define BANKS_H
#include <stdbool.h>
#include <stdint.h>

#define BANKS_GROUPS_MAX 3

typedef struct {
  const char *name;
  uint32_t banks, first, groupBits, groups, quarters, groupStep, start, counter;
  uint32_t lowMask, ramSize, valueAddr, dpc;
} BankScheme;

static inline uint32_t banks_hotspot(const BankScheme *s, uint32_t bank) {
  const uint32_t size = 1u << s->groupBits;
  if (s->counter) return s->first;
  return s->first + (bank / size) * (s->groupStep ? s->groupStep : size) + bank % size;
}

typedef struct {
  uint32_t switches, current, strays;
} BankStats;
extern volatile BankStats vcsromBanks;
bool banks_start(const void *banks, const BankScheme *scheme);

typedef void (*BanksPageWork)(void);
void banks_setPageWork(BanksPageWork work);
typedef struct {
  uint32_t calls, maxCycles, lastCycles, late;
} PageWorkStats;
extern volatile PageWorkStats vcsromPageWork;
#endif
