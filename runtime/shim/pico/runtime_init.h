/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: pico/runtime_init.h
 * Description: Host stand-in for the Pico SDK's: a firmware's functions that
 *              run before main(), in the order of their priorities, at each
 *              start of the board; the PER_CORE ones on core 1 too, at each
 *              launch. The SDK's own ones are not here, only their places.
 */
#ifndef MDFW_SHIM_PICO_RUNTIME_INIT_H
#define MDFW_SHIM_PICO_RUNTIME_INIT_H

#include "pico.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mdfw_initializer {
  struct mdfw_initializer *next;
  const char *priority;
  void (*run)(void);
} mdfw_initializer_t;
void mdfw_add_initializer(mdfw_initializer_t *initializer);

#ifdef __cplusplus
}
#endif

/* It ends with a declaration, for the semicolon that follows. */
#define PICO_RUNTIME_INIT_FUNC(func, priority_string)                          \
  static __attribute__((constructor)) void mdfw_init_##func(void) {             \
    static mdfw_initializer_t mine;                                            \
    mine.priority = priority_string;                                           \
    mine.run = (void (*)(void))(func);                                         \
    mdfw_add_initializer(&mine);                                               \
  }                                                                            \
  struct mdfw_initializer
#define PICO_RUNTIME_INIT_FUNC_HW(func, priority_string) PICO_RUNTIME_INIT_FUNC(func, priority_string)
#define PICO_RUNTIME_INIT_FUNC_RUNTIME(func, priority_string) PICO_RUNTIME_INIT_FUNC(func, priority_string)
#define PICO_RUNTIME_INIT_FUNC_PER_CORE(func, priority_string) PICO_RUNTIME_INIT_FUNC(func, "ZZZZZ." priority_string)

/* The SDK 2.3.1's places. */
#ifndef PICO_RUNTIME_INIT_EARLIEST
#define PICO_RUNTIME_INIT_EARLIEST "00001"
#endif
#ifndef PICO_RUNTIME_INIT_BOOTROM_RESET
#define PICO_RUNTIME_INIT_BOOTROM_RESET "00050"
#endif
#ifndef PICO_RUNTIME_INIT_PER_CORE_BOOTROM_RESET
#define PICO_RUNTIME_INIT_PER_CORE_BOOTROM_RESET "00051"
#endif
#ifndef PICO_RUNTIME_INIT_PER_CORE_H3_IRQ_REGISTERS
#define PICO_RUNTIME_INIT_PER_CORE_H3_IRQ_REGISTERS "00060"
#endif
#ifndef PICO_RUNTIME_INIT_RP2350_SLEEP_FIX
#define PICO_RUNTIME_INIT_RP2350_SLEEP_FIX "00070"
#endif
#ifndef PICO_RUNTIME_INIT_EARLY_RESETS
#define PICO_RUNTIME_INIT_EARLY_RESETS "00100"
#endif
#ifndef PICO_RUNTIME_INIT_USB_POWER_DOWN
#define PICO_RUNTIME_INIT_USB_POWER_DOWN "00101"
#endif
#ifndef PICO_RUNTIME_INIT_PER_CORE_ENABLE_COPROCESSORS
#define PICO_RUNTIME_INIT_PER_CORE_ENABLE_COPROCESSORS "00200"
#endif
#ifndef PICO_RUNTIME_INIT_AEABI_BIT_OPS
#define PICO_RUNTIME_INIT_AEABI_BIT_OPS "00275"
#endif
#ifndef PICO_RUNTIME_INIT_AEABI_MEM_OPS
#define PICO_RUNTIME_INIT_AEABI_MEM_OPS "00300"
#endif
#ifndef PICO_RUNTIME_INIT_AEABI_FLOAT
#define PICO_RUNTIME_INIT_AEABI_FLOAT "00350"
#endif
#ifndef PICO_RUNTIME_INIT_AEABI_DOUBLE
#define PICO_RUNTIME_INIT_AEABI_DOUBLE "00350"
#endif
#ifndef PICO_RUNTIME_INIT_CLOCKS
#define PICO_RUNTIME_INIT_CLOCKS "00500"
#endif
#ifndef PICO_RUNTIME_INIT_POST_CLOCK_RESETS
#define PICO_RUNTIME_INIT_POST_CLOCK_RESETS "00600"
#endif
#ifndef PICO_RUNTIME_INIT_LOW_POWER_CACHE_UNPIN
#define PICO_RUNTIME_INIT_LOW_POWER_CACHE_UNPIN "00650"
#endif
#ifndef PICO_RUNTIME_INIT_RP2040_GPIO_IE_DISABLE
#define PICO_RUNTIME_INIT_RP2040_GPIO_IE_DISABLE "00700"
#endif
#ifndef PICO_RUNTIME_INIT_SPIN_LOCKS_RESET
#define PICO_RUNTIME_INIT_SPIN_LOCKS_RESET "01000"
#endif
#ifndef PICO_RUNTIME_INIT_BOOT_LOCKS_RESET
#define PICO_RUNTIME_INIT_BOOT_LOCKS_RESET "01000"
#endif
#ifndef PICO_RUNTIME_INIT_BOOTROM_LOCKING_ENABLE
#define PICO_RUNTIME_INIT_BOOTROM_LOCKING_ENABLE "01010"
#endif
#ifndef PICO_RUNTIME_INIT_MUTEX
#define PICO_RUNTIME_INIT_MUTEX "01100"
#endif
#ifndef PICO_RUNTIME_INIT_PER_CORE_IRQ_PRIORITIES
#define PICO_RUNTIME_INIT_PER_CORE_IRQ_PRIORITIES "01200"
#endif
#ifndef PICO_RUNTIME_INIT_PER_CORE_INSTALL_STACK_GUARD
#define PICO_RUNTIME_INIT_PER_CORE_INSTALL_STACK_GUARD "10050"
#endif
#ifndef PICO_RUNTIME_INIT_PER_CORE_TLS_SETUP
#define PICO_RUNTIME_INIT_PER_CORE_TLS_SETUP "10060"
#endif
#ifndef PICO_RUNTIME_INIT_INSTALL_RAM_VECTOR_TABLE
#define PICO_RUNTIME_INIT_INSTALL_RAM_VECTOR_TABLE "10080"
#endif
#ifndef PICO_RUNTIME_INIT_DEFAULT_ALARM_POOL
#define PICO_RUNTIME_INIT_DEFAULT_ALARM_POOL "11000"
#endif
#ifndef PICO_RUNTIME_INIT_LOW_POWER_REBOOT_CHECK
#define PICO_RUNTIME_INIT_LOW_POWER_REBOOT_CHECK "11020"
#endif

#endif
