/* Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Host stand-in for hardware/gpio.h: runtime/pins.c. */
#ifndef MDFW_SHIM_HARDWARE_GPIO_H
#define MDFW_SHIM_HARDWARE_GPIO_H
#include "pico.h"
#define GPIO_IN false
#define GPIO_OUT true
enum gpio_function { GPIO_FUNC_XIP, GPIO_FUNC_SPI, GPIO_FUNC_UART, GPIO_FUNC_I2C,
  GPIO_FUNC_PWM, GPIO_FUNC_SIO, GPIO_FUNC_PIO0, GPIO_FUNC_PIO1, GPIO_FUNC_GPCK,
  GPIO_FUNC_USB, GPIO_FUNC_NULL = 0x1f };
enum gpio_drive_strength { GPIO_DRIVE_STRENGTH_2MA, GPIO_DRIVE_STRENGTH_4MA,
  GPIO_DRIVE_STRENGTH_8MA, GPIO_DRIVE_STRENGTH_12MA };
enum gpio_slew_rate { GPIO_SLEW_RATE_SLOW, GPIO_SLEW_RATE_FAST };
enum gpio_irq_level { GPIO_IRQ_LEVEL_LOW = 1, GPIO_IRQ_LEVEL_HIGH = 2,
  GPIO_IRQ_EDGE_FALL = 4, GPIO_IRQ_EDGE_RISE = 8 };
#ifdef __cplusplus
extern "C" {
#endif
typedef void (*gpio_irq_callback_t)(uint gpio, uint32_t event_mask);

void gpio_init(uint gpio);
static inline void gpio_init_mask(uint32_t m) {
  for (uint g = 0; g < 32; g++) if (m >> g & 1u) gpio_init(g);
}
static inline void gpio_deinit(uint g) { gpio_init(g); }

bool gpio_get(uint gpio);
uint32_t gpio_get_all(void);
uint64_t gpio_get_all64(void);

void gpio_put(uint gpio, bool value);
void gpio_put_masked64(uint64_t mask, uint64_t value);
bool gpio_get_out_level(uint gpio);
static inline void gpio_put_masked(uint32_t m, uint32_t v) { gpio_put_masked64(m, v); }
static inline void gpio_put_all(uint32_t v) { gpio_put_masked64(0xffffffffu, v); }
static inline void gpio_set_mask(uint32_t m) { gpio_put_masked64(m, m); }
static inline void gpio_clr_mask(uint32_t m) { gpio_put_masked64(m, 0); }
static inline void gpio_xor_mask64(uint64_t m) {
  for (uint g = 0; g < 48; g++) if (m >> g & 1u) gpio_put(g, !gpio_get_out_level(g));
}
static inline void gpio_xor_mask(uint32_t m) { gpio_xor_mask64(m); }
static inline void gpio_set_mask64(uint64_t m) { gpio_put_masked64(m, m); }
static inline void gpio_clr_mask64(uint64_t m) { gpio_put_masked64(m, 0); }

void gpio_set_dir(uint gpio, bool out);
void gpio_set_dir_masked64(uint64_t mask, uint64_t out);
static inline void gpio_set_dir_masked(uint32_t m, uint32_t v) { gpio_set_dir_masked64(m, v); }
static inline void gpio_set_dir_out_masked(uint32_t m) { gpio_set_dir_masked64(m, m); }
static inline void gpio_set_dir_in_masked(uint32_t m) { gpio_set_dir_masked64(m, 0); }
static inline void gpio_set_dir_out_masked64(uint64_t m) { gpio_set_dir_masked64(m, m); }
static inline void gpio_set_dir_in_masked64(uint64_t m) { gpio_set_dir_masked64(m, 0); }

void gpio_set_pulls(uint gpio, bool up, bool down);
static inline void gpio_pull_up(uint g) { gpio_set_pulls(g, true, false); }
static inline void gpio_pull_down(uint g) { gpio_set_pulls(g, false, true); }
static inline void gpio_disable_pulls(uint g) { gpio_set_pulls(g, false, false); }

static inline void gpio_set_function(uint g, enum gpio_function f) { (void)g; (void)f; }
static inline void gpio_set_drive_strength(uint g, enum gpio_drive_strength d) { (void)g; (void)d; }
static inline void gpio_set_slew_rate(uint g, enum gpio_slew_rate s) { (void)g; (void)s; }
static inline void gpio_set_input_enabled(uint g, bool e) { (void)g; (void)e; }

/* Interrupts on the edges of the buttons. */
uint32_t gpio_get_irq_event_mask(uint gpio);
void gpio_acknowledge_irq(uint gpio, uint32_t event_mask);
void gpio_set_irq_enabled(uint gpio, uint32_t event_mask, bool enabled);
void gpio_set_irq_callback(gpio_irq_callback_t callback);
void gpio_set_irq_enabled_with_callback(uint gpio, uint32_t event_mask, bool enabled,
                                        gpio_irq_callback_t callback);
void gpio_add_raw_irq_handler_masked64(uint64_t gpio_mask, irq_handler_t handler);
void gpio_remove_raw_irq_handler_masked64(uint64_t gpio_mask, irq_handler_t handler);
static inline void gpio_add_raw_irq_handler_masked(uint32_t m, irq_handler_t h) {
  gpio_add_raw_irq_handler_masked64(m, h);
}
static inline void gpio_add_raw_irq_handler(uint g, irq_handler_t h) {
  gpio_add_raw_irq_handler_masked64(1ull << g, h);
}
static inline void gpio_remove_raw_irq_handler(uint g, irq_handler_t h) {
  gpio_remove_raw_irq_handler_masked64(1ull << g, h);
}
#ifdef __cplusplus
}
#endif
/* The SDK's debug pins, which a firmware may leave in: nothing to toggle. */
#define CU_REGISTER_DEBUG_PINS(...)
#define CU_SELECT_DEBUG_PINS(x)
#define DEBUG_PINS_ENABLED(p) false
#define DEBUG_PINS_SET(p, v) ((void)0)
#define DEBUG_PINS_CLR(p, v) ((void)0)
#define DEBUG_PINS_XOR(p, v) ((void)0)
#endif
