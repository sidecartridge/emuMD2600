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
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* dladdr, and the registers in ucontext.h */
#endif
#include "turns.h"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#if defined(__linux__)
#include <ucontext.h>
#endif

#include "durations.h"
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
/* See mdfw_spin(). */
#define SPINS 1000u
/* The same on the emulator's thread, where nothing can wait. */
#define CONSOLE_READS 1000000u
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
  uint64_t busy;     /* and not before this one */
  uint64_t asked;    /* the earliest time it asked about in this turn */
  uint64_t polled;   /* sources polled in this turn, a bit each */
  uint64_t sources;  /* and those that it took something from too */
  uint64_t watching; /* while it waits: the ones that wake it */
  bool idle;         /* it waits in a loop that found nothing */
  unsigned clock_reads, spins;
} core_t;

/* The baton outlives a reboot (ram.c), as does the clock (mdfw_board). */
static pthread_mutex_t s_lock MDFW_KEEP = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_given[3] MDFW_KEEP = {
    PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER};
static int s_turn MDFW_KEEP = MDFW_CONSOLE;
static uint64_t s_start MDFW_KEEP; /* the board's last start */
static uint32_t s_hz MDFW_KEEP = 1182298;
static bool s_every_cycle MDFW_KEEP;

static core_t s_core[2];
static unsigned s_console_reads; /* in this bus call */
static __thread int s_self = MDFW_CONSOLE;

int mdfw_turn_self(void) { return s_self; }

/* ------------------------------------------------------------------ */
/* The clock                                                            */
/* ------------------------------------------------------------------ */

uint64_t mdfw_cycle(void) { return mdfw_board->cycle; }
uint32_t mdfw_clock_hz(void) { return s_hz; }

uint64_t mdfw_cycles_up(void) { return mdfw_board->cycle - s_start; }

static uint64_t us_of(uint64_t cycles) {
  return cycles / s_hz * 1000000u + cycles % s_hz * 1000000u / s_hz;
}
uint64_t mdfw_time_us(void) { return us_of(mdfw_board->cycle - s_start); }
uint64_t mdfw_powered_us(void) { return us_of(mdfw_board->cycle); }

static uint64_t cycles_in(uint64_t us) {
  if (us / 1000000u >= MDFW_NEVER / s_hz - 1u) return MDFW_NEVER;
  return us / 1000000u * s_hz + (us % 1000000u * s_hz + 999999u) / 1000000u;
}
uint64_t mdfw_cycle_of_us(uint64_t us) {
  const uint64_t cycles = cycles_in(us);
  return cycles < MDFW_NEVER - s_start ? s_start + cycles : MDFW_NEVER;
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
  if (!c->live) pthread_exit(NULL); /* given up as stuck, and it was not */
  pthread_mutex_lock(&s_lock);
  give(c->from);
  while (s_turn != s_self) pthread_cond_wait(&s_given[s_self], &s_lock);
  pthread_mutex_unlock(&s_lock);
  c->polled = c->sources = c->watching = 0;
  c->clock_reads = c->spins = 0;
  c->asked = MDFW_NEVER;
  if (c->stopping) pthread_exit(NULL);
}

/* A thread in a loop that never waits: macOS does not cancel one, but a signal
 * gets to it. It ends only where it runs the firmware's own code: inside
 * printf or malloc it would leave their locks taken for the whole process. */
enum { NOTHING, STOPPED, GO_ON, END };
static volatile int s_verdict;
static void *volatile s_stopped_at;

static void *program_counter(void *context) {
  ucontext_t *u = context;
#if defined(__APPLE__) && defined(__aarch64__)
  return (void *)__darwin_arm_thread_state64_get_pc(u->uc_mcontext->__ss);
#elif defined(__APPLE__)
  return (void *)u->uc_mcontext->__ss.__rip;
#elif defined(__aarch64__)
  return (void *)u->uc_mcontext.pc;
#else
  return (void *)u->uc_mcontext.gregs[REG_RIP];
#endif
}

static void on_signal(int sig, siginfo_t *info, void *context) {
  (void)sig;
  (void)info;
  s_stopped_at = program_counter(context);
  __atomic_store_n(&s_verdict, STOPPED, __ATOMIC_SEQ_CST);
  int verdict;
  while ((verdict = __atomic_load_n(&s_verdict, __ATOMIC_SEQ_CST)) == STOPPED) {
  }
  if (verdict == END) pthread_exit(NULL);
}

static void end_loop(pthread_t thread) {
  const struct timespec ms = {0, 1000000};
  struct sigaction stop = {.sa_sigaction = on_signal, .sa_flags = SA_SIGINFO}, before;
  Dl_info ours, there;
  dladdr((void *)s_core, &ours);
  sigaction(SIGUSR2, &stop, &before);
  for (int tries = 1000, verdict = GO_ON; verdict != END; tries--) {
    __atomic_store_n(&s_verdict, NOTHING, __ATOMIC_SEQ_CST);
    if (pthread_kill(thread, SIGUSR2) != 0) break; /* it has ended */
    for (int wait = 1000; wait && __atomic_load_n(&s_verdict, __ATOMIC_SEQ_CST) != STOPPED; wait--) {
      nanosleep(&ms, NULL);
    }
    const bool own = dladdr(s_stopped_at, &there) && there.dli_fbase == ours.dli_fbase;
    verdict = own || tries <= 0 ? END : GO_ON;
    __atomic_store_n(&s_verdict, verdict, __ATOMIC_SEQ_CST);
    nanosleep(&ms, NULL);
  }
  pthread_join(thread, NULL);
  sigaction(SIGUSR2, &before, NULL);
}

/* The core has a turn, and the caller (the console, or core 0 stopping core 1)
 * goes on when it is over. */
static void turn(int core) {
  const int me = s_self;
  struct timespec limit;
  clock_gettime(CLOCK_REALTIME, &limit);
  limit.tv_sec++;
  /* A second at a time: a computer that sleeps meanwhile takes only one. */
  int seconds = STUCK_SECONDS;
  pthread_mutex_lock(&s_lock);
  s_core[core].from = me;
  give(core);
  while (s_turn != me) {
    if (pthread_cond_timedwait(&s_given[me], &s_lock, &limit) == ETIMEDOUT && s_turn != me) {
      clock_gettime(CLOCK_REALTIME, &limit);
      limit.tv_sec++;
      if (--seconds > 0) continue;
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

void mdfw_core_busy(int core, uint64_t cycles) {
  const uint64_t now = mdfw_board->cycle;
  core_t *c = &s_core[core];
  c->busy = (c->busy > now ? c->busy : now) + cycles;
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
  if (until <= mdfw_board->cycle) { /* no wait: a loop of these is one on the clock */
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

void mdfw_yield(void) {
  s_core[s_self].until = mdfw_board->cycle;
  park(&s_core[s_self]);
}

void mdfw_wait_forever(void) {
  for (;;) mdfw_wait(NULL, NULL, MDFW_NEVER);
}

static void idle_wait(core_t *c, uint64_t cycles) {
  uint64_t until = mdfw_board->cycle + (s_every_cycle ? 1u : cycles);
  if (c->asked < until) until = c->asked;
  c->watching = c->sources;
  c->idle = true;
  mdfw_wait(NULL, NULL, until > mdfw_board->cycle ? until : mdfw_board->cycle + 1u);
  c->idle = false;
}

/* A timer's callback, or a poll beside main, in a loop: time stands still. */
static void console_read(void) {
  if (++s_console_reads < CONSOLE_READS) return;
  s_console_reads = 0;
  panic("a timer's callback goes round a loop that waits: no time passes in it");
}

bool mdfw_idle(unsigned source) {
  if (s_self == MDFW_CONSOLE) {
    console_read();
    return false;
  }
  core_t *c = &s_core[s_self];
  const uint64_t bit = 1ull << source;
  c->clock_reads = 0;
  c->sources |= bit;
  if (!(c->polled & bit)) {
    c->polled |= bit;
    return false;
  }
  idle_wait(c, (c->polled & (1ull << MDFW_POLL_BUS)) ? 1u : IDLE_CYCLES);
  return true;
}

void mdfw_found(unsigned source) {
  if (s_self == MDFW_CONSOLE) return;
  s_core[s_self].sources |= 1ull << source;
  if (!mdfw_time_on()) return;
  s_core[s_self].polled = 0;
  s_core[s_self].clock_reads = 0;
}

void mdfw_wake(unsigned source) {
  for (int i = 0; i < 2; i++) {
    if (s_core[i].live && (s_core[i].watching >> source & 1u)) s_core[i].woken = true;
  }
}

void mdfw_wake_idle(void) {
  for (int i = 0; i < 2; i++) {
    if (s_core[i].live && s_core[i].idle) s_core[i].woken = true;
  }
}

void mdfw_clock_read(void) {
  if (s_self == MDFW_CONSOLE) {
    console_read();
    return;
  }
  core_t *c = &s_core[s_self];
  if (++c->clock_reads < CLOCK_READS) return;
  idle_wait(c, CLOCK_CYCLES);
}

void mdfw_clock_asked(uint64_t us) {
  if (s_self == MDFW_CONSOLE) return;
  const uint64_t cycle = mdfw_cycle_of_us(us);
  if (cycle < s_core[s_self].asked) s_core[s_self].asked = cycle;
}

void mdfw_spin(void) {
  if (s_self == MDFW_CONSOLE) return;
  core_t *c = &s_core[s_self];
  if (++c->spins >= SPINS) idle_wait(c, CLOCK_CYCLES);
}

void mdfw_spin_on(unsigned source) {
  if (s_self == MDFW_CONSOLE) {
    console_read();
    return;
  }
  s_core[s_self].sources |= 1ull << source;
  mdfw_spin();
}

/* ------------------------------------------------------------------ */
/* Locks                                                                */
/* ------------------------------------------------------------------ */

/* Asked by the console for the core that waits. */
static bool is_free(void *lock) { return ((const mdfw_lock_t *)lock)->owner == 0; }

bool mdfw_trylock(mdfw_lock_t *lock) {
  if (lock->owner && lock->owner != s_self + 1) return false;
  lock->owner = s_self + 1;
  lock->depth++;
  return true;
}

void mdfw_lock(mdfw_lock_t *lock) {
  mdfw_spin();
  if (!lock->owner && s_self != MDFW_CONSOLE) {
    const core_t *other = &s_core[s_self ^ 1];
    if (other->live && other->ready == is_free && other->arg == lock) {
      mdfw_yield(); /* after it, in this cycle */
    }
  }
  while (!mdfw_trylock(lock)) mdfw_wait(is_free, lock, MDFW_NEVER);
}

void mdfw_unlock(mdfw_lock_t *lock) {
  if (lock->depth && --lock->depth) return;
  lock->owner = 0;
  mdfw_wake(MDFW_POLL_LOCK);
}

/* ------------------------------------------------------------------ */
/* The console's side                                                   */
/* ------------------------------------------------------------------ */

void mdfw_turns_power_on(uint32_t clock_hz, bool every_cycle, bool cold) {
  if (cold) mdfw_board->cycle = 0;
  s_start = mdfw_board->cycle;
  if (clock_hz) s_hz = clock_hz;
  s_every_cycle = every_cycle;
}

static bool due(const core_t *c) {
  if (c->busy > mdfw_board->cycle) return false;
  return c->live && (c->woken || c->until <= mdfw_board->cycle || (c->ready && c->ready(c->arg)));
}

void mdfw_turns_run(void) {
  s_console_reads = 0;
  if (mdfw_runtime_halted()) return;
  mdfw_runtime_pins_advance();
  if (!mdfw_runtime_irqs_off()) {
    const bool pins = mdfw_runtime_pins_irq();
    if (mdfw_runtime_run_timers(mdfw_time_us()) || pins) {
      mdfw_runtime_irq_ran();
      mdfw_time_interrupted();
    }
  }
  for (unsigned n = 0; n < TURNS_A_CYCLE;) {
    bool any = false;
    for (int i = 0; i < 2; i++) {
      if (mdfw_runtime_halted() || !due(&s_core[i])) continue;
      s_core[i].woken = false;
      turn(i);
      mdfw_time_worked(i);
      any = true;
      n++;
    }
    if (!any) return;
  }
}

bool mdfw_runtime_irq_due(void) {
  return mdfw_runtime_timers_next() <= mdfw_time_us() ||
         mdfw_runtime_pins_next() <= mdfw_powered_us();
}

uint64_t mdfw_turns_next(void) {
  uint64_t next = mdfw_cycle_of_us(mdfw_runtime_timers_next());
  const uint64_t button = cycles_in(mdfw_runtime_pins_next());
  if (button < next) next = button;
  for (int i = 0; i < 2; i++) {
    if (due(&s_core[i])) return mdfw_board->cycle + 1u; /* TURNS_A_CYCLE stopped it */
    if (!s_core[i].live) continue;
    const core_t *c = &s_core[i];
    /* What it is busy with may have hidden that it was woken. */
    const uint64_t at = c->busy > mdfw_board->cycle ? c->busy : c->until;
    if (at < next) next = at;
  }
  return next > mdfw_board->cycle ? next : mdfw_board->cycle + 1u;
}

void mdfw_turns_set_cycle(uint64_t cycle) { mdfw_board->cycle = cycle; }
