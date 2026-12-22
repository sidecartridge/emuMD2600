/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: modelled.h
 * Description: Included by mdfw first in each source of a firmware: its own
 *              functions with these names give way to the runtime's (weak),
 *              which stand for loops that only mean something on real pins.
 */
#if __has_include("banks.h") && __has_include("romemul.h")
#include "banks.h"
#pragma weak banks_start
#if defined(VCSROM_PAGEWORK) && (VCSROM_PAGEWORK != 0)
#pragma weak banks_setPageWork
#endif
#endif
