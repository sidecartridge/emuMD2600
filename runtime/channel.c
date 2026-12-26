/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: channel.c
 * Description: The command channel's capture, for a firmware that has a
 *              channel.h and VCSROM_CHANNEL: the 6507 sends a byte by reading
 *              an address of a page. On the board core 1 reads the pins many
 *              times a cycle and takes one byte from each stay on the pages,
 *              once the address has held for 300 ns. Here core 1 has its turn
 *              in a stay's first cycle, and the firmware's own
 *              channel_captureStay() is called once, with pins and a cycle
 *              counter that change as it reads them: the address held for a
 *              cycle, and then gone.
 *
 *              A stay lasts while the address is on the pages, whichever it
 *              is, and is lost if core 1 is busy all through it. The lines
 *              settling, and so a stay that is too short, are not here.
 *
 *              The option channel.late=US makes the board hear each byte that
 *              much later, and channel.late=never not at all: for the 6507's
 *              own waits.
 */
#include "engine.h"
#include "hardware/clocks.h"
#include "mdfw.h"
#include "pico.h"
#include "runtime.h"
#include "turns.h"

#if defined(VCSROM_CHANNEL) && (VCSROM_CHANNEL != 0) && __has_include("channel.h")
#include "channel.h"
#elif defined(VCSROM_CHANNEL) && (VCSROM_CHANNEL != 0)
#error "VCSROM_CHANNEL is set: add the folder of the firmware's channel.h to mdfw.ini's include"
#endif

#ifdef CHANNEL_PAGE_MASK /* as tests/banks/channel.h, not another one */

static uint32_t s_pins; /* A0-A11 and CE, as the firmware reads them */
static uint32_t s_stay; /* the stay that it captures */
static bool s_on_page, s_taken;
/* channel_captureStay()'s reads so far: of the pins, of the counter. */
static bool s_capturing;
static unsigned s_pin_reads;

/* channel.late: the stays that have begun, until the board hears them. */
#define LATE_DEPTH 256u
typedef struct {
  uint32_t pins;
  uint64_t heard_at;
} late_t;
static late_t s_late[LATE_DEPTH];
static uint32_t s_late_first, s_late_count;
static bool s_is_late;
static uint64_t s_late_cycles; /* MDFW_NEVER */

void mdfw_channel_reset(void) {
  s_on_page = s_taken = s_capturing = false;
  s_late_first = s_late_count = 0;
  const char *late = mdfw_option("channel.late");
  s_is_late = late != NULL;
  if (!late) return;
  char *end;
  const uint64_t us = strtoull(late, &end, 10);
  if (strcmp(late, "never") == 0) {
    s_late_cycles = MDFW_NEVER;
  } else if (end == late || *end) {
    mdfw_runtime_fault("channel.late=%s: microseconds, or never", late);
  } else {
    s_late_cycles = us * mdfw_clock_hz() / 1000000u;
  }
}

void mdfw_channel_cycle(uint16_t addr) {
  s_pins = (uint32_t)(addr & 0xFFFu) << ADDR_GPIO_BASE | (uint32_t)(addr >> 12 & 1u) << CE_GPIO;
  s_on_page = channel_onWindow(s_pins);
  if (!s_on_page) s_taken = false;
  if (!s_is_late || !s_on_page || s_taken || mdfw_banks_working() || s_late_cycles == MDFW_NEVER) return;
  s_taken = true;
  if (s_late_count == LATE_DEPTH) {
    mdfw_runtime_fault("channel.late: more than %u bytes wait to be heard", LATE_DEPTH);
    return;
  }
  s_late[(s_late_first + s_late_count++) % LATE_DEPTH] = (late_t){s_pins, mdfw_cycle() + s_late_cycles};
}

static bool waiting(void *arg) {
  (void)arg;
  if (s_is_late) return s_late_count && s_late[s_late_first].heard_at <= mdfw_cycle();
  return s_on_page && !s_taken;
}
bool mdfw_channel_waiting(void) { return waiting(NULL); }

void mdfw_channel_take(void) {
  s_stay = s_pins;
  if (!s_is_late) {
    s_taken = true;
  } else {
    s_stay = s_late[s_late_first].pins;
    s_late_first = (s_late_first + 1u) % LATE_DEPTH;
    s_late_count--;
  }
  s_capturing = true;
  s_pin_reads = 0;
  channel_captureStay(s_stay, 0);
  s_capturing = false;
  mdfw_wake_idle(); /* core 0 looks for the byte in a variable */
}

bool mdfw_channel_pins(uint32_t *pins) {
  if (!s_capturing || mdfw_turn_self() != 1) return false;
  *pins = s_pin_reads++ == 0 ? s_stay : 0;
  return true;
}

bool mdfw_channel_counter(uint32_t *cycles) {
  if (!s_capturing || mdfw_turn_self() != 1) return false;
  *cycles = clock_get_hz(clk_sys) / mdfw_clock_hz(); /* since the stay began */
  return true;
}

void mdfw_channel_loop(void) {
  if (mdfw_turn_self() != 1 || mdfw_banks_working()) return;
  mdfw_log("core 1 reads the pins' registers itself: from here on it is the command channel's capture");
  for (;;) {
    mdfw_wait(waiting, NULL, MDFW_NEVER);
    mdfw_channel_take();
  }
}

#else
void mdfw_channel_reset(void) {
  if (mdfw_option("channel.late")) mdfw_log("channel.late: this build has no command channel");
}
void mdfw_channel_cycle(uint16_t addr) { (void)addr; }
bool mdfw_channel_waiting(void) { return false; }
void mdfw_channel_take(void) {}
bool mdfw_channel_pins(uint32_t *pins) {
  (void)pins;
  return false;
}
bool mdfw_channel_counter(uint32_t *cycles) {
  (void)cycles;
  return false;
}
void mdfw_channel_loop(void) {}
#endif
