/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: pins.c
 * Description: The RP2350B's 48 pins (hardware/gpio.h). The cartridge port's
 *              have what is on the bus. The three buttons are pressed by a
 *              schedule, with their edges as interrupts, and the two LEDs are
 *              reported. Any other pin that the firmware does not drive reads
 *              low, or high with its pull-up.
 *
 * Options: select=MS[+HOLD][,MS[+HOLD]...], and the same for up= and down=:
 *          the button is held at MS milliseconds from power-on, for HOLD (200
 *          without one), as EmuMD's select=.
 */
#include "engine.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "runtime.h"
#include "turns.h"

/* The board's pins, unless its header (mdfw.ini's board) says otherwise. */
#ifndef DATA_GPIO_BASE
#define DATA_GPIO_BASE 32 /* D0 */
#endif
#ifndef SELECT_GPIO
#define SELECT_GPIO 1
#endif
#ifndef SELECT_UP_GPIO
#define SELECT_UP_GPIO 22
#endif
#ifndef SELECT_DOWN_GPIO
#define SELECT_DOWN_GPIO 31
#endif
#ifndef EMUL_LED_GPIO
#define EMUL_LED_GPIO 4
#endif
#ifndef VOL_LED_GPIO
#define VOL_LED_GPIO 5
#endif

#define PINS 48u
#define BIT(pin) (1ull << (pin))
#define ADDR_PINS (0xFFFull << ADDR_GPIO_BASE)
#define DATA_PINS (0xFFull << DATA_GPIO_BASE)
#define BUS_PINS (ADDR_PINS | BIT(CE_GPIO) | DATA_PINS)

/* What the firmware set: all as after a reset. */
static uint64_t s_out, s_output, s_pull_up;

/* ------------------------------------------------------------------ */
/* The LEDs                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
  const char *name;
  uint pin;
} led_t;
static const led_t s_leds[2] = {{"EMUL", EMUL_LED_GPIO}, {"VOL", VOL_LED_GPIO}};

/* Reported, and counted from power-on. */
mdfw_led_t mdfw_leds[2] MDFW_KEEP;

static void leds_update(void) {
  for (int i = 0; i < 2; i++) {
    const uint8_t on = (s_out & s_output & BIT(s_leds[i].pin)) != 0;
    if (on == mdfw_leds[i].on) continue;
    mdfw_leds[i].on = on;
    mdfw_leds[i].changes++;
    mdfw_log("%s LED %s at %.3f ms", s_leds[i].name, on ? "on" : "off",
             (double)mdfw_powered_us() / 1000.0);
  }
}

/* ------------------------------------------------------------------ */
/* The buttons                                                          */
/* ------------------------------------------------------------------ */

#define HOLD_MS 200u
#define MAX_PRESSES 64

typedef struct {
  const char *option;
  uint pin;
  unsigned presses;
  struct {
    uint64_t from, to; /* us from power-on */
  } press[MAX_PRESSES];
} button_t;

static button_t s_buttons[3] = {{.option = "select", .pin = SELECT_GPIO},
                                {.option = "up", .pin = SELECT_UP_GPIO},
                                {.option = "down", .pin = SELECT_DOWN_GPIO}};
static uint64_t s_pressed;               /* the pins of those held */
/* Held by a run's script, in the order of s_buttons (`mdfw.buttons`): a finger
 * stays there when the power goes. */
uint8_t mdfw_buttons MDFW_KEEP;
static uint8_t s_buttons_seen;
static uint64_t s_next_change = MDFW_NEVER; /* us from power-on */

static void read_schedule(button_t *b) {
  b->presses = 0;
  const char *spec = mdfw_option(b->option);
  if (!spec) return;
  for (const char *p = spec;;) {
    char *end;
    const unsigned long long at = strtoull(p, &end, 10);
    unsigned long long hold = HOLD_MS;
    bool good = end != p && *p != '-';
    if (good && *end == '+') {
      p = end + 1;
      hold = strtoull(p, &end, 10);
      good = end != p && *p != '-' && hold > 0;
    }
    if (!good || (*end && *end != ',') || b->presses == MAX_PRESSES) {
      mdfw_runtime_fault("%s=%s: not MS[+HOLD], with commas between, up to %d of them",
                         b->option, spec, MAX_PRESSES);
      b->presses = 0;
      return;
    }
    b->press[b->presses].from = at * 1000u;
    b->press[b->presses++].to = (at + hold) * 1000u;
    if (!*end) return;
    p = end + 1;
  }
}

static uint64_t levels(void);
static bool pin_level(uint pin);

/* ------------------------------------------------------------------ */
/* Their interrupts: core 0's, as the timers'                           */
/* ------------------------------------------------------------------ */

#define MAX_HANDLERS 8
static struct {
  uint64_t pins;
  irq_handler_t handler;
} s_handlers[MAX_HANDLERS];
static gpio_irq_callback_t s_callback;
static uint8_t s_enabled[PINS], s_events[PINS];
static bool s_bank_on, s_any_event;

static void edge(uint pin, bool high) {
  if (pin >= PINS) return;
  s_events[pin] |= high ? GPIO_IRQ_EDGE_RISE : GPIO_IRQ_EDGE_FALL;
  s_any_event = true;
}

uint32_t gpio_get_irq_event_mask(uint pin) {
  return pin < PINS ? (uint32_t)(s_events[pin] & s_enabled[pin]) : 0;
}
void gpio_acknowledge_irq(uint pin, uint32_t events) {
  if (pin < PINS) s_events[pin] &= (uint8_t)~events;
}
void gpio_set_irq_enabled(uint pin, uint32_t events, bool on) {
  if (pin >= PINS) return;
  if (on && (events & (GPIO_IRQ_LEVEL_LOW | GPIO_IRQ_LEVEL_HIGH))) {
    mdfw_log("pin %u: only the edges' interrupts are modelled, not the levels'", pin);
  }
  s_events[pin] &= (uint8_t)~events; /* as the SDK clears the old ones */
  if (on) s_enabled[pin] |= (uint8_t)events;
  else s_enabled[pin] &= (uint8_t)~events;
}
void gpio_set_irq_callback(gpio_irq_callback_t callback) { s_callback = callback; }
void gpio_set_irq_enabled_with_callback(uint pin, uint32_t events, bool on,
                                        gpio_irq_callback_t callback) {
  gpio_set_irq_enabled(pin, events, on);
  gpio_set_irq_callback(callback);
  if (on) mdfw_irq_bank0_enable(true);
}
void gpio_add_raw_irq_handler_masked64(uint64_t pins, irq_handler_t handler) {
  for (int i = 0; i < MAX_HANDLERS; i++) {
    if (s_handlers[i].handler) continue;
    s_handlers[i].pins = pins;
    s_handlers[i].handler = handler;
    return;
  }
  panic("more than %d raw GPIO handlers", MAX_HANDLERS);
}
void gpio_remove_raw_irq_handler_masked64(uint64_t pins, irq_handler_t handler) {
  for (int i = 0; i < MAX_HANDLERS; i++) {
    if (s_handlers[i].pins == pins && s_handlers[i].handler == handler) s_handlers[i].handler = NULL;
  }
}
void mdfw_irq_bank0_enable(bool on) { s_bank_on = on; }
void mdfw_irq_bank0_handler(irq_handler_t handler, bool add) {
  if (add) gpio_add_raw_irq_handler_masked64(UINT64_MAX, handler);
  else gpio_remove_raw_irq_handler_masked64(UINT64_MAX, handler);
}

static uint64_t pins_asking(void) {
  uint64_t asking = 0;
  if (!s_bank_on || !s_any_event) return 0;
  for (uint pin = 0; pin < PINS; pin++) {
    if (gpio_get_irq_event_mask(pin)) asking |= BIT(pin);
  }
  s_any_event = asking != 0;
  return asking;
}

bool mdfw_runtime_pins_irq(void) {
  const uint64_t asking = pins_asking();
  if (!asking) return false;
  uint64_t raw = 0;
  for (int i = 0; i < MAX_HANDLERS; i++) {
    if (!s_handlers[i].handler) continue;
    raw |= s_handlers[i].pins;
    if (s_handlers[i].pins & asking) s_handlers[i].handler();
  }
  for (uint pin = 0; pin < PINS; pin++) {
    const uint32_t events = gpio_get_irq_event_mask(pin);
    if (!events || !(asking & ~raw & BIT(pin))) continue;
    gpio_acknowledge_irq(pin, events);
    if (s_callback) s_callback(pin, events);
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* Time                                                                 */
/* ------------------------------------------------------------------ */

/* At once if an interrupt waits for them to be on. */
uint64_t mdfw_runtime_pins_next(void) {
  return pins_asking() || mdfw_buttons != s_buttons_seen ? 0 : s_next_change;
}

void mdfw_runtime_pins_advance(void) {
  const uint64_t now = mdfw_powered_us();
  if (now < s_next_change && mdfw_buttons == s_buttons_seen) return;
  s_buttons_seen = mdfw_buttons;
  uint64_t pressed = 0, next = MDFW_NEVER;
  for (int i = 0; i < 3; i++) {
    const button_t *b = &s_buttons[i];
    if (mdfw_buttons >> i & 1u) pressed |= BIT(b->pin);
    for (unsigned n = 0; n < b->presses; n++) {
      const uint64_t from = b->press[n].from, to = b->press[n].to;
      if (now >= from && now < to) pressed |= BIT(b->pin);
      if (now < from && from < next) next = from;
      if (now < to && now >= from && to < next) next = to;
    }
  }
  const uint64_t before = levels();
  s_pressed = pressed;
  const uint64_t changed = before ^ levels();
  s_next_change = next;
  for (int i = 0; i < 3; i++) {
    const uint pin = s_buttons[i].pin;
    if (changed & BIT(pin)) edge(pin, pin_level(pin));
  }
  if (changed) mdfw_wake(MDFW_POLL_PINS);
}

/* As after a reset of the chip. A button that is held stays held. */
void mdfw_runtime_pins_reset(void) {
  s_out = s_output = s_pull_up = 0;
  memset(s_enabled, 0, sizeof(s_enabled));
  memset(s_events, 0, sizeof(s_events));
  memset(s_handlers, 0, sizeof(s_handlers));
  s_callback = NULL;
  s_bank_on = false;
  leds_update();
}

void mdfw_runtime_pins_power_on(bool cold) {
  if (cold) memset(mdfw_leds, 0, sizeof(mdfw_leds));
  mdfw_runtime_pins_reset();
  for (int i = 0; i < 3; i++) read_schedule(&s_buttons[i]);
  s_pressed = 0;
  s_next_change = 0;
  mdfw_runtime_pins_advance();
  memset(s_events, 0, sizeof(s_events)); /* held from before is no edge */
}

/* ------------------------------------------------------------------ */
/* The levels                                                           */
/* ------------------------------------------------------------------ */

static uint64_t levels(void) {
  const uint16_t addr = mdfw_engine_addr();
  const uint64_t bus = (uint64_t)(addr & 0xFFFu) << ADDR_GPIO_BASE |
                       (uint64_t)mdfw_engine_data() << DATA_GPIO_BASE |
                       (addr & 0x1000u ? BIT(CE_GPIO) : 0u);
  const uint64_t in = s_pull_up | s_pressed;
  const uint64_t other = (s_out & s_output) | (in & ~s_output);
  return (bus & BUS_PINS) | (other & ~BUS_PINS & (BIT(PINS) - 1u));
}
static bool pin_level(uint pin) { return pin < PINS && (levels() & BIT(pin)); }

uint64_t gpio_get_all64(void) {
  mdfw_idle(MDFW_POLL_BUS);
  return levels();
}
uint32_t gpio_get_all(void) { return (uint32_t)gpio_get_all64(); }
bool gpio_get(uint pin) {
  if (pin >= PINS) panic("gpio_get(%u): the board has %u pins", pin, PINS);
  mdfw_idle(BIT(pin) & BUS_PINS ? MDFW_POLL_BUS : MDFW_POLL_PINS);
  return pin_level(pin);
}

void gpio_put_masked64(uint64_t mask, uint64_t value) {
  s_out = (s_out & ~mask) | (value & mask);
  leds_update();
}
void gpio_put(uint pin, bool value) {
  gpio_put_masked64(BIT(pin % 64u), value ? UINT64_MAX : 0);
}
bool gpio_get_out_level(uint pin) { return s_out >> (pin % 64u) & 1u; }

void gpio_set_dir_masked64(uint64_t mask, uint64_t out) {
  s_output = (s_output & ~mask) | (out & mask);
  leds_update();
}
void gpio_set_dir(uint pin, bool out) {
  gpio_set_dir_masked64(BIT(pin % 64u), out ? UINT64_MAX : 0);
}

/* An input, low: gpio_init's. */
void gpio_init(uint pin) {
  gpio_set_dir(pin, GPIO_IN);
  gpio_put(pin, false);
}

void gpio_set_pulls(uint pin, bool up, bool down) {
  (void)down; /* low is what a pin reads anyway */
  if (up) s_pull_up |= BIT(pin % 64u);
  else s_pull_up &= ~BIT(pin % 64u);
}
