/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: multicore.c
 * Description: The RP2350's second core as a host thread: launching it,
 *              the two 8-deep inter-core FIFOs, the 32 spin locks,
 *              critical sections, mutexes, semaphores and SEV/WFE.
 *              All of them wait through turns.c, whose baton is what makes
 *              plain variables enough here.
 */

#include "durations.h"
#include "engine.h"
#include "hardware/sync.h"
#include "pico.h"
#include "pico/multicore.h"
#include "pico/sem.h"
#include "pico/sync.h"
#include "runtime.h"
#include "turns.h"

/* 0 on the emulator's thread too: the timer's interrupt is core 0's. */
uint get_core_num(void) { return mdfw_turn_self() == 1 ? 1u : 0u; }

static uint64_t deadline(uint64_t us) {
  if (us) mdfw_time_settle();
  return mdfw_cycle_of_us(mdfw_time_us() + us);
}

/* ------------------------------------------------------------------ */
/* Events (SEV / WFE)                                                   */
/* ------------------------------------------------------------------ */

static bool s_event[2]; /* each core's event register */

static bool event_set(void *core) { return s_event[*(uint *)core]; }

void mdfw_sev(void) { s_event[0] = s_event[1] = true; }
void mdfw_wfe(void) {
  uint core = get_core_num();
  mdfw_wait(event_set, &core, deadline(1000));
  s_event[core] = false;
}

/* The timers' interrupts, core 0's. A core that waits in a critical section
 * has them off, and they come after it. */
static unsigned s_irqs, s_irqs_off[2];
static bool s_masked; /* save_and_disable_interrupts() on core 0 */

static void irqs_back(void);
bool mdfw_runtime_irqs_off(void) { return s_masked || s_irqs_off[0] || s_irqs_off[1]; }
uint32_t save_and_disable_interrupts(void) {
  if (get_core_num() != 0) return 0;
  const uint32_t before = s_masked;
  s_masked = true;
  return before;
}
void restore_interrupts(uint32_t status) {
  if (get_core_num() != 0) return;
  s_masked = status != 0;
  irqs_back();
}
void mdfw_runtime_irq_ran(void) {
  s_irqs++;
  s_event[0] = true;
}

static bool irq_since(void *before) { return s_irqs != *(unsigned *)before; }
void mdfw_wfi(void) {
  unsigned before = s_irqs;
  /* It also ends for an interrupt that is masked, whose handler the real one
   * calls once they are on again; here it is called at once. */
  const bool masked = s_masked;
  if (get_core_num() == 0) s_masked = false;
  mdfw_wait(irq_since, &before, deadline(1000));
  if (get_core_num() == 0) s_masked = masked;
}

/* They are on again: one that waited comes now, before the core goes on. */
static bool never(void *arg) {
  (void)arg;
  return false;
}
static void irqs_back(void) {
  if (mdfw_turn_self() == MDFW_CONSOLE || mdfw_runtime_irqs_off() || !mdfw_runtime_irq_due()) return;
  mdfw_wait(never, NULL, mdfw_cycle() + 1u);
}

static void irqs_off(void) { s_irqs_off[get_core_num()]++; }
static void irqs_on(void) {
  unsigned *off = &s_irqs_off[get_core_num()];
  if (*off) --*off;
}

/* ------------------------------------------------------------------ */
/* FIFOs: fifo[n] carries words from core n to the other core           */
/* ------------------------------------------------------------------ */

#define FIFO_DEPTH 8

typedef struct {
  uint32_t buf[FIFO_DEPTH];
  unsigned head, count;
} fifo_t;

static fifo_t s_fifo[2];

static fifo_t *fifo_out(void) { return &s_fifo[get_core_num()]; }
static fifo_t *fifo_in(void) { return &s_fifo[get_core_num() ^ 1u]; }
static bool has_room(void *f) { return ((fifo_t *)f)->count < FIFO_DEPTH; }
static bool has_word(void *f) { return ((fifo_t *)f)->count > 0; }

static bool fifo_push(uint32_t v, uint64_t until) {
  fifo_t *f = fifo_out();
  if (!mdfw_wait(has_room, f, until)) return false;
  f->buf[(f->head + f->count++) % FIFO_DEPTH] = v;
  mdfw_wake(MDFW_POLL_FIFO_IN);
  __sev();
  return true;
}

static bool fifo_pop(uint32_t *v, uint64_t until) {
  fifo_t *f = fifo_in();
  if (!mdfw_wait(has_word, f, until)) return false;
  *v = f->buf[f->head];
  f->head = (f->head + 1) % FIFO_DEPTH;
  f->count--;
  mdfw_found(MDFW_POLL_FIFO_IN);
  mdfw_wake(MDFW_POLL_FIFO_OUT);
  return true;
}

bool multicore_fifo_rvalid(void) {
  fifo_t *f = fifo_in();
  if (has_word(f)) mdfw_spin();
  else mdfw_idle(MDFW_POLL_FIFO_IN);
  return has_word(f);
}

bool multicore_fifo_wready(void) {
  fifo_t *f = fifo_out();
  if (has_room(f)) mdfw_spin();
  else mdfw_idle(MDFW_POLL_FIFO_OUT);
  return has_room(f);
}

void multicore_fifo_push_blocking(uint32_t data) { fifo_push(data, MDFW_NEVER); }
bool multicore_fifo_push_timeout_us(uint32_t data, uint64_t timeout_us) {
  return fifo_push(data, deadline(timeout_us));
}
uint32_t multicore_fifo_pop_blocking(void) {
  uint32_t v = 0;
  fifo_pop(&v, MDFW_NEVER);
  return v;
}
bool multicore_fifo_pop_timeout_us(uint64_t timeout_us, uint32_t *out) {
  return fifo_pop(out, deadline(timeout_us));
}
void multicore_fifo_drain(void) {
  fifo_in()->count = 0;
  mdfw_wake(MDFW_POLL_FIFO_OUT);
}

/* ------------------------------------------------------------------ */
/* Core 1                                                               */
/* ------------------------------------------------------------------ */

static void (*s_entry)(void);
static void core1(void) {
  mdfw_runtime_initialize(1);
  s_entry();
}
void multicore_launch_core1(void (*entry)(void)) {
  memset(s_fifo, 0, sizeof(s_fifo));
  s_entry = entry;
  mdfw_core_start(1, core1);
}
void multicore_launch_core1_with_stack(void (*entry)(void), uint32_t *stack_bottom,
                                       size_t stack_size_bytes) {
  (void)stack_bottom;
  (void)stack_size_bytes;
  multicore_launch_core1(entry);
}

/* Stops core 1 where it waits. */
void multicore_reset_core1(void) {
  mdfw_core_stop(1);
  mdfw_banks_stopped();
  s_irqs_off[1] = 0;
}

void mdfw_runtime_multicore_stop(void) {
  multicore_reset_core1();
  s_irqs_off[0] = 0;
  s_masked = false;
  memset(s_fifo, 0, sizeof(s_fifo));
}

/* What a loop does while it waits for the clock, or for a variable. */
void mdfw_tight_loop(void) { mdfw_clock_read(); }

/* ------------------------------------------------------------------ */
/* Locks: spin locks, critical sections, mutexes                        */
/* ------------------------------------------------------------------ */

static spin_lock_t s_spin_regs[32];
static mdfw_lock_t s_spin[32];
static uint32_t s_spin_claimed;

spin_lock_t *spin_lock_instance(uint lock_num) { return &s_spin_regs[lock_num & 31u]; }
uint spin_lock_get_num(spin_lock_t *lock) { return (uint)(lock - s_spin_regs); }
spin_lock_t *spin_lock_init(uint lock_num) { return spin_lock_instance(lock_num); }
int spin_lock_claim_unused(bool required) {
  for (int i = 16; i < 32; i++) {
    if (!(s_spin_claimed & (1u << i))) {
      s_spin_claimed |= 1u << i;
      return i;
    }
  }
  if (required) panic("no spin locks left");
  return -1;
}
void spin_lock_claim(uint lock_num) { s_spin_claimed |= 1u << (lock_num & 31u); }
void spin_lock_unclaim(uint lock_num) { s_spin_claimed &= ~(1u << (lock_num & 31u)); }
void spin_lock_unsafe_blocking(spin_lock_t *lock) {
  mdfw_lock(&s_spin[spin_lock_get_num(lock) & 31u]);
}
void spin_unlock_unsafe(spin_lock_t *lock) {
  mdfw_unlock(&s_spin[spin_lock_get_num(lock) & 31u]);
}
uint32_t spin_lock_blocking(spin_lock_t *lock) {
  spin_lock_unsafe_blocking(lock);
  irqs_off();
  return 0;
}
void spin_unlock(spin_lock_t *lock, uint32_t saved_irq) {
  (void)saved_irq;
  irqs_on();
  spin_unlock_unsafe(lock);
  irqs_back();
}

void critical_section_init(critical_section_t *cs) { cs->impl = calloc(1, sizeof(mdfw_lock_t)); }
void critical_section_init_with_lock_num(critical_section_t *cs, uint lock_num) {
  (void)lock_num;
  critical_section_init(cs);
}
void critical_section_enter_blocking(critical_section_t *cs) {
  mdfw_lock(cs->impl);
  irqs_off();
}
void critical_section_exit(critical_section_t *cs) {
  irqs_on();
  mdfw_unlock(cs->impl);
  irqs_back();
}
void critical_section_deinit(critical_section_t *cs) {
  free(cs->impl);
  cs->impl = NULL;
}

void mutex_init(mutex_t *m) { m->impl = calloc(1, sizeof(mdfw_lock_t)); }
void mutex_enter_blocking(mutex_t *m) { mdfw_lock(m->impl); }
bool mutex_try_enter(mutex_t *m, uint32_t *owner_out) {
  if (owner_out) *owner_out = 0;
  if (mdfw_trylock(m->impl)) {
    mdfw_spin();
    return true;
  }
  mdfw_idle(MDFW_POLL_LOCK);
  return mdfw_trylock(m->impl);
}
void mutex_exit(mutex_t *m) { mdfw_unlock(m->impl); }

/* ------------------------------------------------------------------ */
/* Semaphores                                                           */
/* ------------------------------------------------------------------ */

static bool has_permit(void *sem) { return ((semaphore_t *)sem)->permits > 0; }

void sem_init(semaphore_t *sem, int16_t initial_permits, int16_t max_permits) {
  sem->permits = initial_permits;
  sem->max_permits = max_permits;
}

int sem_available(semaphore_t *sem) {
  if (has_permit(sem)) mdfw_spin();
  else mdfw_idle(MDFW_POLL_SEM);
  return sem->permits;
}

bool sem_release(semaphore_t *sem) {
  if (sem->permits >= sem->max_permits) return false;
  sem->permits++;
  mdfw_wake(MDFW_POLL_SEM);
  __sev();
  return true;
}

void sem_reset(semaphore_t *sem, int16_t permits) {
  sem->permits = permits;
  mdfw_wake(MDFW_POLL_SEM);
}

bool sem_try_acquire(semaphore_t *sem) {
  if (!has_permit(sem)) mdfw_idle(MDFW_POLL_SEM);
  if (!has_permit(sem)) return false;
  sem->permits--;
  return true;
}

bool sem_acquire_block_until(semaphore_t *sem, absolute_time_t until) {
  if (!mdfw_wait(has_permit, sem, mdfw_cycle_of_us(until))) return false;
  sem->permits--;
  return true;
}

void sem_acquire_blocking(semaphore_t *sem) { sem_acquire_block_until(sem, at_the_end_of_time); }
