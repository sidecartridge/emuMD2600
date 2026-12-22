/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: modelled.h
 * Description: Included by mdfw first in each source of a firmware: its own
 *              functions with these names give way to the runtime's (weak),
 *              which stand for loops that only mean something on real pins.
 *              In C++ they are C functions, as the runtime's are.
 */
#if __has_include("banks.h") && __has_include("romemul.h")
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#include "banks.h"
#ifdef BANKS_GROUPS_MAX /* as tests/banks/banks.h, not another one */
#pragma weak banks_start
#if defined(VCSROM_PAGEWORK) && (VCSROM_PAGEWORK != 0)
#pragma weak banks_setPageWork
#endif
#endif
#ifdef __cplusplus
}
#endif
#endif

#if __has_include("handover.h") && __has_include("romemul.h")
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#include "handover.h"
#ifdef HANDOVER_TRIGGER_ADDR /* as tests/handover/handover.h, not another one */
#pragma weak handover_waitTrigger
#endif
#ifdef __cplusplus
}
#endif
#endif
