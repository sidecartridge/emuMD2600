/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: pico.c
 * Description: Host stand-ins for the Pico SDK calls declared in shim/:
 *              time and sleeping (emulated time), clocks, reboots, the
 *              board ID and random numbers.
 */

#include "durations.h"
#include "engine.h"
#include "hardware/clocks.h"
#include "hardware/structs/m33.h"
#include "hardware/structs/sio.h"
#include "hardware/watchdog.h"
#include "pico.h"
#include "pico/rand.h"
#include "pico/time.h"
#include "pico/unique_id.h"
#include "runtime.h"
#include "turns.h"

uint32_t time_us_32(void) { return (uint32_t)time_us_64(); }
uint64_t time_us_64(void) {
  mdfw_clock_read();
  return mdfw_time_us();
}

bool time_reached(absolute_time_t t) {
  if (mdfw_time_us() >= t) {
    mdfw_spin();
    return true;
  }
  mdfw_clock_asked(t);
  mdfw_clock_read(); /* it may wait until then */
  return mdfw_time_us() >= t;
}

/* The registers: each use of one calls these (hardware/timer.h,
 * hardware/structs), so that reading the clock is seen. */
static mdfw_timer_hw_t s_timer_hw;
mdfw_timer_hw_t *mdfw_timer_hw(void) {
  const uint64_t us = time_us_64();
  s_timer_hw.timerawl = s_timer_hw.timelr = (uint32_t)us;
  s_timer_hw.timerawh = s_timer_hw.timehr = (uint32_t)(us >> 32);
  return &s_timer_hw;
}

static mdfw_m33_hw_t s_m33_hw;
mdfw_m33_hw_t *mdfw_m33_hw(void) {
  uint32_t scripted;
  if (mdfw_channel_counter(&scripted)) {
    s_m33_hw.dwt_cyccnt = scripted;
    return &s_m33_hw;
  }
  mdfw_clock_read();
  const uint64_t c = mdfw_cycles_up(), hz = mdfw_clock_hz(), sys = clock_get_hz(clk_sys);
  s_m33_hw.dwt_cyccnt = (uint32_t)(c / hz * sys + c % hz * sys / hz);
  return &s_m33_hw;
}

/* The pins as registers. In a firmware for this board each use is a loop
 * that follows the bus faster than its cycles, which the runtime's models
 * stand for: the core that enters one stays there. */
mdfw_sio_hw_t *mdfw_sio_hw(void) {
  static mdfw_sio_hw_t s_sio_hw;
  uint32_t scripted;
  if (mdfw_channel_pins(&scripted)) {
    s_sio_hw.gpio_in = scripted;
    return &s_sio_hw;
  }
  if (mdfw_turn_self() == MDFW_CONSOLE) return &s_sio_hw;
  mdfw_channel_loop();
  mdfw_log("core %u reads the pins' registers itself: that loop is modelled, not run", get_core_num());
  mdfw_wait_forever();
}

/* A sleep waits for the 6507 to get there. */
void sleep_until(absolute_time_t t) { mdfw_wait(NULL, NULL, mdfw_cycle_of_us(t)); }
void sleep_us(uint64_t us) {
  if (us) mdfw_time_settle();
  sleep_until(mdfw_time_us() + us);
}
void sleep_ms(uint32_t ms) { sleep_us((uint64_t)ms * 1000u); }
/* A timer's callback may do this one, and there it takes no time. */
void busy_wait_until(absolute_time_t t) {
  if (mdfw_turn_self() != MDFW_CONSOLE) sleep_until(t);
}
void busy_wait_us(uint64_t us) {
  if (us) mdfw_time_settle();
  busy_wait_until(mdfw_time_us() + us);
}
void busy_wait_us_32(uint32_t us) { busy_wait_us(us); }
void busy_wait_ms(uint32_t ms) { busy_wait_us((uint64_t)ms * 1000u); }

#ifndef SYS_CLK_HZ
#define SYS_CLK_HZ 150000000 /* the RP2350's, unless the board says */
#endif
static uint32_t s_sys_hz = SYS_CLK_HZ;

bool set_sys_clock_khz(uint32_t freq_khz, bool required) {
  (void)required;
  s_sys_hz = freq_khz * 1000u;
  return true;
}

uint32_t clock_get_hz(enum clock_index clk_index) {
  switch (clk_index) {
    case clk_sys:
      return s_sys_hz;
    case clk_peri:
      return s_sys_hz;
    case clk_usb:
    case clk_adc:
      return 48000000u;
    case clk_ref:
      return 12000000u;
    case clk_rtc:
      return 46875u;
    default:
      return 0;
  }
}

/* Its scratch registers survive a reboot (mdfw_board), not a power cycle. */
watchdog_hw_t *watchdog_hw;
#define REASON_TIMER 1u
#define REASON_FORCE 2u

void watchdog_reboot(uint32_t pc, uint32_t sp, uint32_t delay_ms) {
  (void)sp;
  if (pc) mdfw_log("watchdog_reboot(0x%x): a start at an address is not modelled, the app starts", (unsigned)pc);
  watchdog_hw->scratch[4] = 0; /* as the SDK does: it tells the boot ROM where to start */
  mdfw_runtime_reboot(delay_ms);
}
void watchdog_update(void) { mdfw_runtime_reboot_later(); }

void mdfw_runtime_watchdog_fired(bool by_timer) {
  watchdog_hw->reason = by_timer ? REASON_TIMER : REASON_FORCE;
}
bool watchdog_caused_reboot(void) { return watchdog_hw->reason != 0; }

/* A power cycle, rather than the reboot that follows watchdog_reboot. */
void mdfw_runtime_watchdog_power_on(bool cold) {
  watchdog_hw = &mdfw_board->watchdog;
  if (cold) memset(watchdog_hw, 0, sizeof(*watchdog_hw));
}

void pico_get_unique_board_id(pico_unique_board_id_t *id_out) {
  static const uint8_t def[PICO_UNIQUE_BOARD_ID_SIZE_BYTES] = {
      0xE6, 0x61, 0x41, 0x03, 0xE7, 0x4D, 0x44, 0x01};
  memcpy(id_out->id, def, sizeof(def));
  const char *hex = mdfw_option("board_id");
  if (!hex) return;
  for (int i = 0; i < PICO_UNIQUE_BOARD_ID_SIZE_BYTES && hex[2 * i] && hex[2 * i + 1];
       i++) {
    const char pair[3] = {hex[2 * i], hex[2 * i + 1], 0};
    id_out->id[i] = (uint8_t)strtoul(pair, NULL, 16);
  }
}

void pico_get_unique_board_id_string(char *id_out, uint len) {
  pico_unique_board_id_t id;
  pico_get_unique_board_id(&id);
  char hex[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
  for (int i = 0; i < PICO_UNIQUE_BOARD_ID_SIZE_BYTES; i++) {
    snprintf(hex + 2 * i, 3, "%02X", id.id[i]);
  }
  if (len) snprintf(id_out, len, "%s", hex);
}

/* From the run's seed (SplitMix64), and going on across a reboot. */
void mdfw_runtime_random_seed(uint32_t seed) { mdfw_board->random = seed; }

uint64_t get_rand_64(void) {
  uint64_t z = (mdfw_board->random += 0x9E3779B97F4A7C15u);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBu;
  return z ^ (z >> 31);
}

uint32_t get_rand_32(void) { return (uint32_t)(get_rand_64() >> 32); }

void get_rand_128(rng_128_t *rand128) {
  for (size_t i = 0; i < count_of(rand128->r); i++) rand128->r[i] = get_rand_64();
}
