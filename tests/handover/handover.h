/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: handover.h
 * Description: What runtime/handover.c needs of a firmware's handover.h.
 */
#ifndef HANDOVER_H
#define HANDOVER_H

#include <stdbool.h>
#include <stdint.h>

/* A0-A11 of the read by which the 6507 says it has left the cartridge. */
#define HANDOVER_TRIGGER_ADDR 0xFF0U

/* True at that read; false after waitUs microseconds without it. */
bool handover_waitTrigger(uint32_t waitUs);

#endif
