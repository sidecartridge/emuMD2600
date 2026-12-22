/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: engine.h
 * Description: The bus engine's model (engine.c), as the runtime calls it.
 */
#ifndef MDFW_ENGINE_H
#define MDFW_ENGINE_H

#include <stdbool.h>

#include "emumd2600_plugin.h"

void mdfw_engine_reset(void);
bool mdfw_engine_live(void); /* romemul_start() was called */

/* One cycle with this address on the port (A0-A12); before the cores see it.
 * In a WSYNC the address stays for many. */
void mdfw_engine_cycle(uint16_t addr);
/* What the board drives at the end of the cycle on the port. */
emumd2600_answer_t mdfw_engine_answer(void);

/* What the port's pins have (pins.c). */
uint16_t mdfw_engine_addr(void);
uint8_t mdfw_engine_data(void);
void mdfw_engine_set_data(uint8_t data);

#endif
