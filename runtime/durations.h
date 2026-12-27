/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: durations.h
 * Description: The time that the board takes, for a project whose mdfw.ini has
 *              a [time] section. The durations are declared, never measured.
 *
 *              A work is what a core does in one turn, if it writes in the
 *              memory that the 6507 is served. What it wrote is in flight for
 *              the work's duration: the 6507 reads the old bytes, and then all
 *              the new ones at once. The core is busy until then, and the other
 *              one goes on. A turn that writes nothing there takes no time. A
 *              timer's callback is a work of its own, beside core 0's.
 *
 *              One byte read while it is in flight is old or new, and both are
 *              right (a token that the 6507 polls). Two different ones of the
 *              same work are a page that the 6507 reads half written: the run
 *              ends.
 *
 *              What the runtime writes for the board's own loops (banks.c) is
 *              there at once, and a switch of bank too.
 */
#ifndef MDFW_DURATIONS_H
#define MDFW_DURATIONS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* At a start of the firmware: reads the options. At a power-on (`cold`) the app's
 * image says for both when a cold console reads its first byte. */
void mdfw_time_power_on(bool cold);
/* Nothing is served, and nothing is in flight. */
void mdfw_time_reset(void);
bool mdfw_time_on(void);

/* The 6507 is served from here from now on. What is there already is there, but
 * for what a work has in flight in a part that was served before, and for what
 * this turn has written there: that too, if nothing was served (`dark`). */
void mdfw_time_serve(const void *entries, size_t count, bool dark);
/* A cycle's answer begins: it may be of nothing served. */
void mdfw_time_unasked(void);
/* The entry at `at` as the 6507 reads it. */
uint32_t mdfw_time_entry(const void *at);
/* The 6507 has taken the byte of the last one asked for. */
void mdfw_time_taken(uint16_t addr);
/* The board's own loop has written the entry at `at`. */
void mdfw_time_landed(const void *at);

/* What `core` has written since the last time is in flight, and the core busy.
 * mdfw_time_interrupted(): what a timer's callback has, and the core goes on.
 * mdfw_time_page(): core 1's page work, which takes its time whether it wrote
 * or not; returns when it is over. */
void mdfw_time_worked(int core);
void mdfw_time_interrupted(void);
void mdfw_time_page(void);
/* What the core has written in this turn takes its time now: before a sleep or
 * a flash write, which begin after it. */
void mdfw_time_settle(void);
/* The works that are over by now have landed, in the order that they began: a
 * byte never goes back to what an older one wrote. */
void mdfw_time_land(void);

/* flash.c: the core that calls it is busy with the flash. */
void mdfw_time_flash(uint32_t offset, size_t erased, size_t programmed);

#endif
