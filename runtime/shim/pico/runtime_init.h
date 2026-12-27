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
  static __attribute__((constructor)) void mdfw_add_##func(void) {             \
    static mdfw_initializer_t mine;                                            \
    mine.priority = priority_string;                                           \
    mine.run = (void (*)(void))(func);                                         \
    mdfw_add_initializer(&mine);                                               \
  }                                                                            \
  struct mdfw_initializer
#define PICO_RUNTIME_INIT_FUNC_HW(func, priority_string) PICO_RUNTIME_INIT_FUNC(func, priority_string)
#define PICO_RUNTIME_INIT_FUNC_RUNTIME(func, priority_string) PICO_RUNTIME_INIT_FUNC(func, priority_string)
#define PICO_RUNTIME_INIT_FUNC_PER_CORE(func, priority_string) PICO_RUNTIME_INIT_FUNC(func, "ZZZZZ." priority_string)

/* The SDK 2.3's places. */
#define PICO_RUNTIME_INIT_EARLIEST "00001"
#define PICO_RUNTIME_INIT_BOOTROM_RESET "00050"
#define PICO_RUNTIME_INIT_EARLY_RESETS "00100"
#define PICO_RUNTIME_INIT_USB_POWER_DOWN "00101"
#define PICO_RUNTIME_INIT_CLOCKS "00500"
#define PICO_RUNTIME_INIT_POST_CLOCK_RESETS "00600"
#define PICO_RUNTIME_INIT_SPIN_LOCKS_RESET "01000"
#define PICO_RUNTIME_INIT_BOOT_LOCKS_RESET "01000"
#define PICO_RUNTIME_INIT_MUTEX "01100"
#define PICO_RUNTIME_INIT_INSTALL_RAM_VECTOR_TABLE "10080"
#define PICO_RUNTIME_INIT_DEFAULT_ALARM_POOL "11000"

#endif
