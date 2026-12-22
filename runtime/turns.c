/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: turns.c
 * Description: See turns.h. The cores are host threads, as in EmuMD
 *              (github.com/neilrackett/emumd at b2d60ff), but a baton says
 *              which one runs. All the runtime's state is touched only by
 *              who has it, so nothing else needs a lock.
 */
#include "turns.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>

#include "pico.h"
#include "runtime.h"

/* A core that finds nothing to do looks again after this many cycles (54 us),
 * for what the runtime cannot see, as a variable the other core writes. */
#define IDLE_CYCLES 64u
/* A loop on the clock alone is let go after this many reads in a row (the
 * firmwares' own code makes two), and looks again this many cycles later. */
#define CLOCK_READS 16u
#define CLOCK_CYCLES 8u
/* Two cores that wake each other for ever still let the 6507 go on. */
#define TURNS_A_CYCLE 1000u
/* Real time: a core that runs this long is in a loop with no way out. */
#define STUCK_SECONDS 10

typedef struct {
  pthread_t thread;
  void (*entry)(void);
  bool live, stopping, woken;
  int from; /* who gave it its turn, and gets it back */
  bool (*ready)(void *);
  void *arg;
  uint64_t until;    /* the cycle it has its turn at, whatever happens */
  uint64_t asked;    /* the earliest time it asked about in this turn */
  uint64_t polled;   /* sources polled in this turn, a bit each */
  uint64_t watching; /* and while it waits: the ones that wake it */
  unsigned clock_reads;
} core_t;

/* The baton outlives a reboot (ram.c), as does the clock. */
static pthread_mutex_t s_lock MDFW_KEEP = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_given[3] MDFW_KEEP = {
    PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER};
static int s_turn MDFW_KEEP = MDFW_CONSOLE;
static uint64_t s_cycle MDFW_KEEP;
static uint32_t s_hz MDFW_KEEP = 1182298;
static bool s_every_cycle MDFW_KEEP;

static core_t s_core[2];
static __thread int s_self = MDFW_CONSOLE;

int mdfw_turn_self(void) { return s_self; }

/* ------------------------------------------------------------------ */
/* The clock                                                            */
/* ------------------------------------------------------------------ */

uint64_t mdfw_cycle(void) { return s_cycle; }
uint32_t mdfw_clock_hz(void) { return s_hz; }

uint64_t mdfw_time_us(void) {
  return s_cycle / s_hz * 1000000u + s_cycle % s_hz * 1000000u / s_hz;
}

uint64_t mdfw_cycle_of_us(uint64_t us) {
  if (us / 1000000u >= MDFW_NEVER / s_hz) return MDFW_NEVER;
  return us / 1000000u * s_hz + (us % 1000000u * s_hz + 999999u) / 1000000u;
}

/* ------------------------------------------------------------------ */
/* The baton                                                            */
/* ------------------------------------------------------------------ */

/* With s_lock held. */
static void give(int to) {
  s_turn = to;
  pthread_cond_signal(&s_given[to]);
}

/* A core's thread, until it is given its turn back. */
static void park(core_t *c) {
  pthread_mutex_lock(&s_lock);
  give(c->from);
  while (s_turn != s_self) pthread_cond_wait(&s_given[s_self], &s_lock);
  pthread_mutex_unlock(&s_lock);
  c->polled = c->watching = 0;
  c->clock_reads = 0;
  c->asked = MDFW_NEVER;
  if (c->stopping) pthread_exit(NULL);
}

/* A thread in a loop that never waits: macOS does not cancel one, but a signal
 * gets to it. */
static void leave_loop(int sig) {
  (void)sig;
  pthread_exit(NULL);
}
static void end_loop(pthread_t thread) {
  struct sigaction end = {.sa_handler = leave_loop}, before;
  sigaction(SIGUSR2, &end, &before);
  pthread_kill(thread, SIGUSR2);
  pthread_join(thread, NULL);
  sigaction(SIGUSR2, &before, NULL);
}

/* The core has a turn, and the caller (the console, or core 0 stopping core 1)
 * goes on when it is over. */
static void turn(int core) {
  const int me = s_self;
  struct timespec limit;
  clock_gettime(CLOCK_REALTIME, &limit);
  limit.tv_sec += STUCK_SECONDS;
  pthread_mutex_lock(&s_lock);
  s_core[core].from = me;
  give(core);
  while (s_turn != me) {
    if (pthread_cond_timedwait(&s_given[me], &s_lock, &limit) == ETIMEDOUT && s_turn != me) {
      s_core[core].live = false;
      s_turn = me;
      pthread_mutex_unlock(&s_lock);
      end_loop(s_core[core].thread);
      mdfw_runtime_fault("core %d is in a loop that waits for nothing the runtime can see "
                         "(a variable? add tight_loop_contents())", core);
      pthread_mutex_lock(&s_lock);
    }
  }
  pthread_mutex_unlock(&s_lock);
}

static void *core_main(void *arg) {
  core_t *c = arg;
  s_self = (int)(c - s_core);
  pthread_mutex_lock(&s_lock);
  while (s_turn != s_self) pthread_cond_wait(&s_given[s_self], &s_lock);
  pthread_mutex_unlock(&s_lock);
  if (c->stopping) return NULL;
  c->entry();
  mdfw_wait_forever(); /* a core that returns is idle for good */
}

/* What a thread does last, wherever pthread_exit was called. */
static pthread_key_t s_exit_key MDFW_KEEP;
static pthread_once_t s_exit_once MDFW_KEEP = PTHREAD_ONCE_INIT;
static void at_exit(void *arg) {
  const core_t *c = arg;
  pthread_mutex_lock(&s_lock);
  if (s_turn == c - s_core) give(c->from);
  pthread_mutex_unlock(&s_lock);
}
static void make_key(void) { pthread_key_create(&s_exit_key, at_exit); }

static void *core_thread(void *arg) {
  pthread_setspecific(s_exit_key, arg);
  return core_main(arg);
}

void mdfw_core_start(int core, void (*entry)(void)) {
  core_t *c = &s_core[core];
  mdfw_core_stop(core);
  *c = (core_t){.entry = entry, .live = true, .woken = true,
                .until = MDFW_NEVER, .asked = MDFW_NEVER};
  pthread_once(&s_exit_once, make_key);
  if (pthread_create(&c->thread, NULL, core_thread, c) != 0) {
    c->live = false;
    panic("cannot start core %d's thread", core);
  }
}

void mdfw_core_stop(int core) {
  core_t *c = &s_core[core];
  if (!c->live) return;
  c->stopping = true;
  turn(core);
  if (c->live) pthread_join(c->thread, NULL);
  c->live = false;
}

/* ------------------------------------------------------------------ */
/* Waiting                                                              */
/* ------------------------------------------------------------------ */

bool mdfw_wait(bool (*ready)(void *), void *arg, uint64_t until) {
  if (ready && ready(arg)) return true;
  if (s_self == MDFW_CONSOLE) {
    panic("a timer's callback waits for something that cannot happen until it returns");
  }
  core_t *c = &s_core[s_self];
  if (until <= s_cycle) { /* no wait: a loop of these is one on the clock */
    mdfw_clock_read();
    return ready && ready(arg);
  }
  c->ready = ready;
  c->arg = arg;
  c->until = until;
  park(c);
  c->ready = NULL;
  return ready && ready(arg);
}

void mdfw_wait_forever(void) {
  for (;;) mdfw_wait(NULL, NULL, MDFW_NEVER);
}

static void idle_wait(core_t *c, uint64_t cycles) {
  uint64_t until = s_cycle + (s_every_cycle ? 1u : cycles);
  if (c->asked < until) until = c->asked;
  c->watching = c->polled;
  mdfw_wait(NULL, NULL, until > s_cycle ? until : s_cycle + 1u);
}

bool mdfw_idle(unsigned source) {
  if (s_self == MDFW_CONSOLE) return false;
  core_t *c = &s_core[s_self];
  const uint64_t bit = 1ull << source;
  c->clock_reads = 0;
  if (!(c->polled & bit)) {
    c->polled |= bit;
    return false;
  }
  idle_wait(c, (c->polled & (1ull << MDFW_POLL_BUS)) ? 1u : IDLE_CYCLES);
  return true;
}

void mdfw_wake(unsigned source) {
  for (int i = 0; i < 2; i++) {
    if (s_core[i].live && (s_core[i].watching >> source & 1u)) s_core[i].woken = true;
  }
}

void mdfw_clock_read(void) {
  if (s_self == MDFW_CONSOLE) return;
  core_t *c = &s_core[s_self];
  if (++c->clock_reads < CLOCK_READS) return;
  idle_wait(c, CLOCK_CYCLES);
}

void mdfw_clock_asked(uint64_t us) {
  if (s_self == MDFW_CONSOLE) return;
  const uint64_t cycle = mdfw_cycle_of_us(us);
  if (cycle < s_core[s_self].asked) s_core[s_self].asked = cycle;
}

/* ------------------------------------------------------------------ */
/* The console's side                                                   */
/* ------------------------------------------------------------------ */

void mdfw_turns_power_on(uint32_t clock_hz, bool every_cycle, bool cold) {
  if (cold) s_cycle = 0;
  if (clock_hz) s_hz = clock_hz;
  s_every_cycle = every_cycle;
}

static bool due(const core_t *c) {
  return c->live && (c->woken || c->until <= s_cycle || (c->ready && c->ready(c->arg)));
}

void mdfw_turns_run(void) {
  mdfw_runtime_run_timers(mdfw_time_us());
  for (unsigned n = 0; n < TURNS_A_CYCLE;) {
    bool any = false;
    for (int i = 0; i < 2; i++) {
      if (mdfw_runtime_halted() || !due(&s_core[i])) continue;
      s_core[i].woken = false;
      turn(i);
      any = true;
      n++;
    }
    if (!any) return;
  }
}

uint64_t mdfw_turns_next(void) {
  uint64_t next = mdfw_cycle_of_us(mdfw_runtime_timers_next());
  for (int i = 0; i < 2; i++) {
    if (s_core[i].live && s_core[i].until < next) next = s_core[i].until;
  }
  return next > s_cycle ? next : s_cycle + 1u;
}

void mdfw_turns_set_cycle(uint64_t cycle) { s_cycle = cycle; }
