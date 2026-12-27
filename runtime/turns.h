/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: turns.h
 * Description: Who runs, and the time. The console (the emulator's thread,
 *              in a bus call), core 0 and core 1 take turns: one runs, the
 *              others wait. So a run depends on the 6507's cycles alone and
 *              is the same every time.
 *
 *              A core has its turn until it waits for something, or until it
 *              goes round its loop finding nothing to do (an idle poll). It
 *              takes no time: the clock moves between turns only. With a
 *              [time] section its next turn comes later (durations.h).
 */
#ifndef MDFW_TURNS_H
#define MDFW_TURNS_H

#include <stdbool.h>
#include <stdint.h>

#define MDFW_NEVER UINT64_MAX

/* ---- The clock: the 6507's cycles since the board was powered on ---- */

uint64_t mdfw_cycle(void);
/* The board's own timer: from its last start, power-on or reboot. */
uint64_t mdfw_cycles_up(void);
uint32_t mdfw_clock_hz(void);
uint64_t mdfw_cycle_of_us(uint64_t us); /* the first with that time reached */

/* ---- From a core's thread -------------------------------------------- */

/* Gives the turn up until ready(arg) (NULL: never) or the cycle `until`.
 * Returns whether it was ready. */
bool mdfw_wait(bool (*ready)(void *), void *arg, uint64_t until);
__attribute__((noreturn)) void mdfw_wait_forever(void);

/* The other turns of this cycle, and then this one goes on. */
void mdfw_yield(void);

/* What a loop may poll. Two polls are the same one only if they ask the same
 * source: a loop that watches two things goes round once more. */
enum {
  MDFW_POLL_BUS, /* the cartridge port's pins: new at every cycle */
  MDFW_POLL_PINS,
  MDFW_POLL_FIFO_IN,
  MDFW_POLL_FIFO_OUT,
  MDFW_POLL_LOCK,
  MDFW_POLL_SEM,
  MDFW_POLL_APP,
  MDFW_POLL_WATCH, /* and up: the engine's watchers */
};

/* A poll that found nothing. The second one of a source in a turn gives the
 * turn up, and returns true when the core has it again: ask again. The poll a
 * core wakes from does not count as made. */
bool mdfw_idle(unsigned source);
/* A poll that took something: one that only looks may go on for ever. The core is
 * woken by that source too when it waits in this turn. With declared time the round begins again, so a
 * core waits in the same place of its loop after a work, wherever it was before:
 * what comes during the work is found in the same order. */
void mdfw_found(unsigned source);
/* The source has something: the cores that polled it in the turn that ended in an
 * idle poll have theirs. */
void mdfw_wake(unsigned source);
/* A variable that a loop may be looking at has changed: the cores that wait in
 * an idle poll, of anything, have their turn. A sleep goes on. */
void mdfw_wake_idle(void);

/* A read of the clock. It does not end a turn, as most are in the middle of
 * something, but a loop that does nothing else does. */
void mdfw_clock_read(void);
/* The core asked whether this time has come: it is woken then. */
void mdfw_clock_asked(uint64_t us);
/* Something that says yes at once, as a free lock: a loop round it alone waits
 * for a variable, and ends the turn after very many. */
void mdfw_spin(void);
/* The same for a source that has not begun: the wait ends when it does. */
void mdfw_spin_on(unsigned source);

/* ---- Locks ------------------------------------------------------------- */

/* Recursive. Whoever has it may wait inside. A core that frees it and takes it
 * again lets one that waits for it go first. */
typedef struct {
  int owner; /* mdfw_turn_self() + 1; 0: free */
  unsigned depth;
} mdfw_lock_t;
bool mdfw_trylock(mdfw_lock_t *lock);
void mdfw_lock(mdfw_lock_t *lock);
void mdfw_unlock(mdfw_lock_t *lock);

/* 0 or 1 on a core's thread; MDFW_CONSOLE on the emulator's, where timer
 * callbacks run as the interrupt they are, and cannot wait. */
#define MDFW_CONSOLE 2
int mdfw_turn_self(void);

/* ---- From the emulator's thread --------------------------------------- */

void mdfw_turns_power_on(uint32_t clock_hz, bool every_cycle, bool cold);
void mdfw_core_start(int core, void (*entry)(void));
/* Its thread ends where it waits. From a core too (core 0 resets core 1). */
void mdfw_core_stop(int core);
/* It does not go on for so many cycles more, whatever it waits for (durations.c). */
void mdfw_core_busy(int core, uint64_t cycles);
void mdfw_turns_set_cycle(uint64_t cycle);
/* The timers that are due and the cores that can go on have their turn. */
void mdfw_turns_run(void);
/* The next cycle something is due. */
uint64_t mdfw_turns_next(void);

#endif
