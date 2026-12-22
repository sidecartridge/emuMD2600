/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: pico.h
 * Description: Host stand-in for the Pico SDK's base header, so firmware
 *              code builds unchanged for EmuMD. Only what firmware
 *              logic commonly uses; hardware set-up belongs outside the
 *              .mdfw build (see docs/EMUMD-GUIDE.md). Add headers of your own in
 *              your project's shims folder for anything missing.
 */
#ifndef MDFW_SHIM_PICO_H
#define MDFW_SHIM_PICO_H

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mdfw.h"
#include "pico/error.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned int uint;

/* Placement attributes: everything is "in RAM" on the host. */
#define __not_in_flash(group)
#define __not_in_flash_func(f) f
#define __no_inline_not_in_flash_func(f) __attribute__((noinline)) f
#define __time_critical_func(f) f
#define __in_flash(group)
#define __scratch_x(group)
#define __scratch_y(group)
/* Kept through a reboot, and noise after a power-on (runtime/ram.c). */
#ifdef __APPLE__
#define __uninitialized_ram(v) __attribute__((section("__DATA,__mdfw_uninit"))) v
#else
#define __uninitialized_ram(v) __attribute__((section("mdfw_uninit"))) v
#endif
#ifndef __attribute_used__
#define __attribute_used__ __attribute__((used))
#endif
#ifndef __force_inline
#define __force_inline inline __attribute__((always_inline))
#endif
#ifndef __noinline
#define __noinline __attribute__((noinline))
#endif
#ifndef __unused
#define __unused __attribute__((unused))
#endif
#ifndef __packed
#define __packed __attribute__((packed))
#endif
#ifndef __aligned
#define __aligned(n) __attribute__((aligned(n)))
#endif
#ifndef count_of
#define count_of(a) (sizeof(a) / sizeof((a)[0]))
#endif
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

/* Lets core 1's thread be stopped, and the other thread run. */
void mdfw_tight_loop(void);
#define tight_loop_contents() mdfw_tight_loop()
static inline void __dmb(void) { __sync_synchronize(); }
static inline void __dsb(void) { __sync_synchronize(); }
static inline void __isb(void) { __sync_synchronize(); }
static inline void __compiler_memory_barrier(void) {
  __asm__ volatile("" ::: "memory");
}
/* SEV/WFE/WFI as calls: some host compilers treat the names as ARM
 * builtins. */
void mdfw_sev(void);
void mdfw_wfe(void);
void mdfw_wfi(void);
#define __sev() mdfw_sev()
#define __wfe() mdfw_wfe()
#define __wfi() mdfw_wfi()
/* The SDK's multiply helpers: a 32-bit product, wrapping. */
static inline int32_t __mul_instruction(int32_t a, int32_t b) {
  return (int32_t)((uint32_t)a * (uint32_t)b);
}
#define __fast_mul(a, b) __mul_instruction((a), (b))

/* Interrupts: ROM3 "interrupts" run synchronously on the emulator's thread,
 * so masking them has nothing to do. */
/* Core 0's: the interrupts modelled are its own (runtime/multicore.c). */
uint32_t save_and_disable_interrupts(void);
void restore_interrupts(uint32_t status);
typedef void (*irq_handler_t)(void);

/* Which "core" is running: 0 on the emulator's thread, 1 on core 1's. */
uint get_core_num(void);

void panic(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
__attribute__((noreturn)) static inline void panic_unsupported(void) {
  panic("not supported");
}
static inline void __breakpoint(void) { panic("a breakpoint"); }
#define hard_assert(c) \
  do {                 \
    if (!(c)) panic("assertion failed: %s", #c); \
  } while (0)

/* Time (pico/time.h has the rest). */
typedef uint64_t absolute_time_t;
uint32_t time_us_32(void);
uint64_t time_us_64(void);

/* timer_hw->timerawl / timerawh read the emulated microsecond counter. A
 * register is a call (runtime/pico.c), so that the clock moves on when a
 * loop reads nothing else. */
typedef struct {
  volatile uint32_t timerawl, timerawh;
  volatile uint32_t timelr, timehr;
} mdfw_timer_hw_t;
mdfw_timer_hw_t *mdfw_timer_hw(void);
#define timer_hw mdfw_timer_hw()
#define timer0_hw mdfw_timer_hw()

#ifdef __cplusplus
}
#endif

#endif /* MDFW_SHIM_PICO_H */
