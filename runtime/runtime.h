/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: runtime.h
 * Description: Internal calls between the EmuMD runtime's parts.
 */
#ifndef MDFW_RUNTIME_H
#define MDFW_RUNTIME_H
#include <stdint.h>

#include <stdbool.h>

/* memory.c: ROM4 (the first MDFW_ROM4_WORDS), then ROM3's 64 KB. */
extern uint16_t mdfw_rom_in_ram[2 * 0x8000];

void mdfw_runtime_reboot(uint32_t delay_ms);
void mdfw_runtime_reboot_later(void);
void mdfw_runtime_watchdog_fired(bool by_timer); /* pico.c */

/* The firmware failed: the run ends with this in the report. */
void mdfw_runtime_fault(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* The run has ended, or a reboot is about to start: no core goes on. */
bool mdfw_runtime_halted(void);

/* Pico SDK timers and alarms, fired on the emulator's thread. */
bool mdfw_runtime_run_timers(uint64_t now_us); /* true if one was due */
/* multicore.c: an interrupt came; a critical section keeps them off. */
void mdfw_runtime_irq_ran(void);
bool mdfw_runtime_irq_due(void); /* turns.c: one would run now */
bool mdfw_runtime_irqs_off(void);
uint64_t mdfw_runtime_timers_next(void); /* when the next is due */
void mdfw_runtime_timers_reset(void);
void mdfw_runtime_random_seed(uint32_t seed);

/* ram.c: the .mdfw's variables as they were before the first power-on,
 * put back at every power-on after it, as an RP2040 boots from cleared
 * RAM. A variable marked MDFW_KEEP (after its name) is left as it is:
 * what survives on the real part, and the runtime's locks, clock and
 * whatever else has to outlive a reboot of the firmware. */
#ifdef __APPLE__
#define MDFW_KEEP __attribute__((section("__DATA,__mdfw_keep")))
#else
#define MDFW_KEEP __attribute__((section("mdfw_keep")))
#endif
void mdfw_runtime_ram_power_on(void);
void mdfw_runtime_ram_noise(uint32_t seed); /* at a power-on, after it */
bool mdfw_runtime_ram_incomplete(void);     /* it could not save it all */

void mdfw_runtime_print(const char *text); /* the debug UART */

/* pins.c. Times are in us from power-on, which a reboot does not change. */
typedef struct {
  uint8_t on;
  uint32_t changes;
} mdfw_led_t;
extern mdfw_led_t mdfw_leds[2]; /* EMUL, VOL */
extern uint8_t mdfw_buttons;    /* held by a script: SELECT 1, UP 2, DOWN 4 */
uint64_t mdfw_powered_us(void); /* turns.c */
void mdfw_runtime_pins_power_on(bool cold);
void mdfw_runtime_pins_reset(void);
void mdfw_runtime_pins_advance(void);
uint64_t mdfw_runtime_pins_next(void); /* when a button changes next */
bool mdfw_runtime_pins_irq(void);      /* true if a handler was called */

void mdfw_runtime_watchdog_power_on(bool cold);
void mdfw_runtime_flash_power_on(void);
void mdfw_runtime_flash_power_off(void);
void mdfw_runtime_fatfs_reset(void);
void mdfw_runtime_multicore_stop(void);

/* Wi-Fi (runtime/wifi, in a firmware built with it; no-ops otherwise):
 * background work on the emulator's thread, holding a fast-forwarding
 * emulator back to the network's pace (once a frame), and switching the
 * chip off. */
void mdfw_runtime_async_turn(void);
void mdfw_runtime_wifi_pace(uint64_t now_us);
void mdfw_runtime_wifi_power_off(void);

/* Bluetooth (runtime/bluepad32, in a firmware built with it; no-ops
 * otherwise): the scripted pads' turn, from cyw43_arch_poll(), and
 * switching the controller off. */
void mdfw_runtime_bt_poll(void);
void mdfw_runtime_bt_power_off(void);

#include <stddef.h>
void *mdfw_hostdir_open(const char *path);
void mdfw_hostdir_close(void *d);
void mdfw_hostdir_rewind(void *d);
const char *mdfw_hostdir_next(void *d);
bool mdfw_hostdir_find(const char *dir, const char *name, char *found,
                       size_t foundlen);

#endif
