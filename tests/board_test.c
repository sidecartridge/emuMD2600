/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: board_test.c
 * Description: What the runtime puts in place of the 2600 board's parts: the
 *              48 pins with the bus, the buttons and the LEDs on them, the
 *              flash with Booster's settings, the watchdog's delay and the
 *              jump to Booster.
 */
#include "console.h"

#include "hardware/flash.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"
#include "runtime.h"

bool romemul_start(const uint8_t *rom);

static uint8_t s_rom[4096] __attribute__((aligned(4096)));
static void (*s_main)(void);
static void app_main(void) { s_main(); }
static void (*s_shutdown)(void);
static void app_shutdown(void) { if (s_shutdown) s_shutdown(); }
const mdfw_app_t mdfw_app = {.name = "board", .version = "v0", .main = app_main, .shutdown = app_shutdown};

static void start(void (*fw)(void), const char *options) {
  s_main = fw;
  CHECK(console_on(options) == 0);
}
static void stop(void) { s_plugin->power_off(); }

/* ---- The pins ----------------------------------------------------------- */

#define SELECT 1u
#define UP 22u
#define DOWN 31u
#define PORT (0xFFFull << 6 | 1ull << 30 | 0xFFull << 32)

static uint64_t s_idle, s_pulled, s_pins;
static uint32_t s_low;
static bool s_33, s_41;

static void fw_idle(void) {
  s_idle = gpio_get_all64();
  s_33 = gpio_get(33);
  s_41 = gpio_get(41);
  gpio_pull_up(41);
  gpio_set_dir(47, GPIO_OUT);
  gpio_put(47, 1);
  s_pulled = gpio_get_all64();
  gpio_pull_down(41);
  romemul_start(s_rom);
  for (;;) sleep_ms(1);
}
static void fw_bus(void) {
  romemul_start(s_rom);
  for (;;) {
    s_pins = gpio_get_all64();
    s_low = gpio_get_all();
  }
}

static void check_pins(void) {
  start(fw_idle, "");
  CHECK(s_idle == 0);
  CHECK(!s_33 && !s_41);
  CHECK(s_pulled == (1ull << 41 | 1ull << 47));
  stop();

  start(fw_bus, "select=0+1000");
  s_rom[0x234] = 0xA5;
  CHECK(console_read(0x1234) == 0xA5);
  CHECK((s_pins & PORT) == (0x234ull << 6 | 1ull << 30 | 0xA5ull << 32));
  CHECK((s_pins & ~PORT) == 1ull << SELECT);
  CHECK(s_low == (uint32_t)s_pins);
  console_cycle(0x0081, 0x3C, 1); /* a write to the console's RAM */
  CHECK((s_pins & PORT) == (0x081ull << 6 | 0x3Cull << 32));
  CHECK(console_read(0x1234) == 0xA5);
  console_cycle(0x0082, 0x3D, 0); /* and a read of it */
  CHECK((s_pins & PORT) == (0x082ull << 6 | 0x3Dull << 32));
  stop();
}

/* ---- The buttons -------------------------------------------------------- */

static const uint s_buttons[3] = {SELECT, UP, DOWN};
static struct {
  uint pin;
  uint32_t events, at;
} s_edge[16];
static volatile unsigned s_edges;

static void on_edge(uint pin, uint32_t events) {
  if (s_edges < 16) {
    s_edge[s_edges].pin = pin;
    s_edge[s_edges].events = events;
    s_edge[s_edges].at = time_us_32();
  }
  s_edges++;
}
static void raw_handler(void) {
  for (int i = 0; i < 3; i++) {
    const uint32_t events = gpio_get_irq_event_mask(s_buttons[i]);
    if (!events) continue;
    gpio_acknowledge_irq(s_buttons[i], events);
    on_edge(s_buttons[i], events);
  }
}
static bool s_held_at_start;
static volatile unsigned s_wakes;
static volatile uint32_t s_seen_off;
static void fw_buttons(void) {
  s_held_at_start = gpio_get(SELECT);
  if (mdfw_option("raw")) {
    gpio_add_raw_irq_handler_masked64(1ull << SELECT | 1ull << UP | 1ull << DOWN, raw_handler);
  }
  for (int i = 0; i < 3; i++) {
    gpio_init(s_buttons[i]);
    gpio_pull_down(s_buttons[i]);
    gpio_set_irq_enabled(s_buttons[i], GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true);
  }
  if (!mdfw_option("raw")) gpio_set_irq_callback(on_edge);
  if (mdfw_option("off")) {
    const uint32_t before = save_and_disable_interrupts();
    const uint32_t nested = save_and_disable_interrupts();
    romemul_start(s_rom);
    irq_set_enabled(IO_IRQ_BANK0, true);
    sleep_us(4000);
    restore_interrupts(nested);
    sleep_us(1000);
    s_seen_off = s_edges;
    restore_interrupts(before);
    for (;;) sleep_ms(1);
  }
  irq_set_enabled(IO_IRQ_BANK0, true);
  romemul_start(s_rom);
  for (;;) {
    __wfi();
    s_wakes++;
  }
}

static bool edge_is(unsigned n, uint pin, uint32_t events, uint32_t at) {
  return n < s_edges && s_edge[n].pin == pin && s_edge[n].events == events &&
         s_edge[n].at >= at && s_edge[n].at <= at + 1;
}
static void check_edges(const char *options) {
  s_edges = s_wakes = 0;
  start(fw_buttons, options);
  CHECK(!s_held_at_start);
  console_until_us(6500);
  CHECK(s_edges == 6);
  CHECK(edge_is(0, SELECT, GPIO_IRQ_EDGE_RISE, 1000) && edge_is(1, UP, GPIO_IRQ_EDGE_RISE, 2000));
  CHECK(edge_is(2, SELECT, GPIO_IRQ_EDGE_FALL, 3000) && edge_is(3, UP, GPIO_IRQ_EDGE_FALL, 4000));
  CHECK(edge_is(4, DOWN, GPIO_IRQ_EDGE_RISE, 5000) && edge_is(5, DOWN, GPIO_IRQ_EDGE_FALL, 6000));
  CHECK(s_wakes == 6);
  stop();
}

static void check_buttons(void) {
  check_edges("select=1+2\nup=2+2\ndown=5+1\nraw");
  check_edges("select=1+2\nup=2+2\ndown=5+1");
  /* With the interrupts off they wait: one of each button, with all it saw. */
  s_edges = 0;
  start(fw_buttons, "select=1+2,8+1\noff\nraw");
  console_until_us(6000);
  CHECK(s_seen_off == 0 && s_edges == 1);
  CHECK(edge_is(0, SELECT, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, 5000));
  console_until_us(10000);
  CHECK(s_edges == 3);
  stop();
  /* Held from power-on: seen by a read, with no edge until it is let go. */
  s_edges = 0;
  start(fw_buttons, "select=0+3");
  CHECK(s_held_at_start && s_edges == 0);
  console_until_us(4000);
  CHECK(s_edges == 1 && edge_is(0, SELECT, GPIO_IRQ_EDGE_FALL, 3000));
  stop();
  static const char *const bad[] = {"select=x", "up=5+", "down=5+0", "select=1,", "up=-4"};
  for (int i = 0; i < 5; i++) {
    CHECK(console_on(bad[i]) == 0 && s_end_code == EMUMD2600_END_FAULT);
    stop();
  }
}

/* A run's script writes mdfw.buttons between two bus calls: an edge for each,
 * beside the options' presses, and a loop that polls the pin sees it. */
static void fw_poll(void);
static uint32_t s_pressed_at;
static void check_script(void) {
  static const struct {
    uint32_t at_us;
    uint8_t held;
  } script[] = {{1000, 1}, {2000, 3}, {4000, 4}, {6000, 0}};
  s_edges = 0;
  start(fw_buttons, "up=3+2");
  for (int i = 0; i < 4; i++) {
    console_until_us(script[i].at_us);
    mdfw_board->buttons = script[i].held;
  }
  console_until_us(8000);
  CHECK(s_edges == 6);
  CHECK(edge_is(0, SELECT, GPIO_IRQ_EDGE_RISE, 1000));
  CHECK(edge_is(1, UP, GPIO_IRQ_EDGE_RISE, 2000));
  CHECK((edge_is(2, SELECT, GPIO_IRQ_EDGE_FALL, 4000) && edge_is(3, DOWN, GPIO_IRQ_EDGE_RISE, 4000)) ||
        (edge_is(3, SELECT, GPIO_IRQ_EDGE_FALL, 4000) && edge_is(2, DOWN, GPIO_IRQ_EDGE_RISE, 4000)));
  CHECK(edge_is(4, UP, GPIO_IRQ_EDGE_FALL, 5000)); /* the option's, by then */
  CHECK(edge_is(5, DOWN, GPIO_IRQ_EDGE_FALL, 6000));
  stop();

  s_pressed_at = 0;
  start(fw_poll, "");
  console_until_us(3000);
  CHECK(s_pressed_at == 0);
  mdfw_board->buttons = 1;
  console_cycle(0x80, 0, 0);
  console_cycle(0x80, 0, 0);
  CHECK(s_pressed_at >= 3000 && s_pressed_at <= 3010);
  stop();
  mdfw_board->buttons = 0;
}

/* Other ways to ask for the same: a handler of the whole bank; a masked loop
 * that never waits outside the mask; a pin whose level a press cannot change;
 * a button that ends a wait before the 6507 runs. */
static repeating_timer_t s_timer;
static volatile unsigned s_ticks;
static bool on_tick(repeating_timer_t *rt) {
  (void)rt;
  s_ticks++;
  return true;
}
static void enable_edges(void) {
  gpio_pull_down(SELECT);
  gpio_set_irq_enabled(SELECT, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true);
  irq_set_enabled(IO_IRQ_BANK0, true);
}
static void fw_bank(void) {
  irq_set_exclusive_handler(IO_IRQ_BANK0, raw_handler);
  enable_edges();
  romemul_start(s_rom);
  for (;;) sleep_ms(1000);
}
static void fw_masked(void) {
  gpio_set_irq_callback(on_edge);
  enable_edges();
  add_repeating_timer_us(-1000, on_tick, NULL, &s_timer);
  romemul_start(s_rom);
  for (;;) {
    const uint32_t before = save_and_disable_interrupts();
    (void)gpio_get(UP);
    restore_interrupts(before);
  }
}
static void fw_pulled_up(void) {
  gpio_set_irq_callback(on_edge);
  enable_edges();
  gpio_pull_up(SELECT);
  romemul_start(s_rom);
  for (;;) sleep_ms(1000);
}
static void fw_before(void) {
  gpio_set_irq_callback(on_edge);
  enable_edges();
  sleep_us(300);
  while (!s_edges) __wfi();
  /* An edge from before a pin's interrupt is on is not one to serve. */
  sleep_ms(3);
  gpio_set_irq_enabled(UP, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true);
  romemul_start(s_rom);
  for (;;) sleep_ms(1000);
}
static void check_other_ways(void) {
  s_edges = 0;
  start(fw_bank, "select=1+2");
  console_until_us(4000);
  CHECK(s_edges == 2 && edge_is(1, SELECT, GPIO_IRQ_EDGE_FALL, 3000));
  stop();
  s_edges = s_ticks = 0;
  start(fw_masked, "select=5+5");
  console_until_us(20500);
  CHECK(s_ticks == 20 && s_edges == 2);
  stop();
  s_edges = 0;
  start(fw_pulled_up, "select=1+2");
  console_until_us(4000);
  CHECK(s_edges == 0);
  stop();
  s_edges = 0;
  start(fw_before, "select=2+20\nup=3+1");
  CHECK(s_edges == 1 && edge_is(0, SELECT, GPIO_IRQ_EDGE_RISE, 2000));
  console_until_us(23000);
  CHECK(s_edges == 2 && edge_is(1, SELECT, GPIO_IRQ_EDGE_FALL, 22000));
  stop();
}

/* A loop that polls a button sees it at once, not at its next look. */
static void fw_poll(void) {
  romemul_start(s_rom);
  while (!gpio_get(SELECT)) {
  }
  s_pressed_at = time_us_32();
  for (;;) sleep_ms(1000);
}
static void check_poll(void) {
  for (int at = 1; at < 6; at++) {
    char option[20];
    snprintf(option, sizeof(option), "select=%d", at);
    start(fw_poll, option);
    console_until_us(8000);
    CHECK(s_pressed_at >= (uint32_t)at * 1000u && s_pressed_at <= (uint32_t)at * 1000u + 1u);
    stop();
  }
}

/* ---- The LEDs ----------------------------------------------------------- */

static void fw_leds(void) {
  gpio_put(4, 1); /* not an output yet */
  sleep_us(100);
  gpio_init(4);
  gpio_set_dir(4, GPIO_OUT);
  gpio_put(4, 1);
  gpio_put(4, 1);
  romemul_start(s_rom);
  sleep_us(1000);
  gpio_init_mask(1u << 5);
  gpio_set_dir_out_masked(1u << 5);
  gpio_xor_mask(1u << 5);
  if (mdfw_option("reboot") && !watchdog_caused_reboot()) watchdog_reboot(0, 0, 0);
  for (;;) sleep_ms(1);
}
static unsigned variable(const char *name) {
  for (const emumd2600_variable_t *v = s_plugin->variables; v->name; v++) {
    if (!strcmp(v->name, name)) return v->size == 1 ? *(const uint8_t *)v->at : *(const uint32_t *)v->at;
  }
  CHECK(!"the variable");
  return 0;
}
static void check_leds(void) {
  start(fw_leds, "");
  CHECK(variable("mdfw.emul_led") == 1 && variable("mdfw.emul_led_changes") == 1);
  CHECK(variable("mdfw.vol_led") == 0 && logged("EMUL LED on at 0.1"));
  console_until_us(2000);
  CHECK(variable("mdfw.vol_led") == 1 && variable("mdfw.vol_led_changes") == 1);
  CHECK(logged("VOL LED on at 1.1"));
  stop();
  /* A reboot puts them out, and they are counted from power-on. */
  start(fw_leds, "reboot");
  console_until_us(1090);
  for (int i = 0; i < 4000; i++) console_cycle(0x80, 0, 0);
  CHECK(variable("mdfw.emul_led") == 0 && variable("mdfw.emul_led_changes") == 2);
  for (int i = 0; i < 9000; i++) console_cycle(0x80, 0, 0);
  CHECK(variable("mdfw.emul_led") == 1 && variable("mdfw.emul_led_changes") == 3);
  stop();
}

/* ---- Booster and its settings ------------------------------------------- */

static const char *setting(const char *key) {
  const char *sector = (const char *)XIP_BASE + 0xFFF000;
  if (strcmp(sector, "MAGICVERSION") || strcmp(sector + 31, "305397761")) return NULL;
  for (const char *e = sector + 127; *e && (uint8_t)*e != 0xFF; e += 127) {
    if (!strcmp(e, key)) return e + 31;
  }
  return NULL;
}
static void fw_jump(void) {
  const uint32_t *vectors = (const uint32_t *)(XIP_BASE + 0x800000);
  if (vectors[0] != 0xFFFFFFFFu) poweronHostJump(vectors[0], vectors[1]);
  romemul_start(s_rom);
  for (;;) sleep_ms(1);
}

extern uint8_t mdfw_flash[MDFW_FLASH_BYTES];

static void check_booster(void) {
  /* The flash is blank at the first power-on only. */
  static const char file[] = "build/board_test.flash";
  FILE *f = fopen(file, "wb");
  const uint32_t vectors[2] = {0x20082000, 0x108001F5};
  CHECK(f && fseek(f, 0x800000, SEEK_SET) == 0 && fwrite(vectors, 1, 8, f) == 8);
  if (f) fclose(f);
  start(fw_jump, "flash=build/board_test.flash");
  CHECK(s_end_code == EMUMD2600_END_BOOSTER);
  CHECK(!strcmp(s_end_why, "the app entered Booster (stack 0x20082000, reset 0x108001f5)"));
  stop();
  remove(file);
  CHECK(setting("BOOT_FEATURE") && !strcmp(setting("BOOT_FEATURE"),
                                           "01234567-89ab-4cde-8f01-23456789abcd"));
  CHECK(setting("TV_STANDARD") && !strcmp(setting("TV_STANDARD"), "PAL"));
  CHECK(!setting("NOT_THERE"));
}

/* ---- The power is cut --------------------------------------------------- */

static uint32_t s_at;
static volatile unsigned s_past;
/* Three sectors in one call, a reboot, and two pages. */
static void fw_write(void) {
  static const uint8_t mark[2 * FLASH_PAGE_SIZE] = {0xD3, 0xDE, 0xFF, 0xFF};
  if (!watchdog_caused_reboot()) {
    flash_range_erase(s_at, 3 * FLASH_SECTOR_SIZE);
    watchdog_reboot(0, 0, 0);
  }
  flash_range_program(s_at, mark, sizeof(mark));
  s_past++;
  romemul_start(s_rom);
  for (;;) sleep_ms(1);
}
static void erase_more(void) { flash_range_erase(0x410000, FLASH_SECTOR_SIZE); }
static void check_power_cut(void) {
  static const struct {
    uint32_t at;
    int cut, sectors, pages, slot;
  } cases[] = {{0x400000, 1, 0, 0, 0}, {0x400000, 3, 2, 0, 0}, {0x400000, 4, 3, 0, 0}, {0x400000, 5, 3, 1, 0},
               {0x400000, 6, 3, 2, 0}, {0, 1, 0, 0, 0},        {0, 2, 1, 0, 2},        {0, 5, 3, 1, 1}};
  for (unsigned n = 0; n < count_of(cases); n++) {
    const int writes = cases[n].sectors + cases[n].pages;
    char option[40];
    snprintf(option, sizeof(option), "flash.cut=%d", cases[n].cut);
    s_at = cases[n].at;
    memset(mdfw_flash + s_at, 0x55, 3 * FLASH_SECTOR_SIZE);
    mdfw_board->slot = 0;
    s_past = 0;
    start(fw_write, option);
    console_until_us(20000); /* past the reboot */
    CHECK(s_end_code == (writes < 5 ? EMUMD2600_END_POWER_CUT : 0) && s_past == (writes == 5));
    CHECK(mdfw_board->flash_writes == (uint32_t)writes && mdfw_board->slot == cases[n].slot);
    CHECK(!strstr(s_end_why, "no image") == (cases[n].slot != 2));
    for (int i = 0; i < 3; i++) {
      const uint8_t *sector = mdfw_flash + s_at + i * FLASH_SECTOR_SIZE;
      CHECK(sector[FLASH_SECTOR_SIZE - 1] == (i < cases[n].sectors ? 0xFF : 0x55));
      if (i == 0) CHECK(sector[0] == (cases[n].pages ? 0xD3 : cases[n].sectors ? 0xFF : 0x55));
    }
    CHECK(mdfw_flash[s_at + FLASH_PAGE_SIZE] == (cases[n].pages == 2 ? 0 : cases[n].sectors ? 0xFF : 0x55));
    stop();
    memset(mdfw_flash + s_at, 0xFF, 3 * FLASH_SECTOR_SIZE);
  }
  /* A shutdown() is not called with no power, and cannot be cut at the end: the
   * reboot's is the 4th write, and the run's the 7th. */
  for (int cut = 3; cut < 8; cut += cut == 3 ? 1 : 3) {
    s_at = 0x400000;
    s_shutdown = erase_more;
    start(fw_write, cut == 3 ? "flash.cut=3" : cut == 4 ? "flash.cut=4" : "flash.cut=7");
    console_until_us(20000);
    mdfw_flash[0x410000] = 0x55;
    CHECK(s_end_code == (cut < 7 ? EMUMD2600_END_POWER_CUT : 0));
    stop();
    CHECK(mdfw_flash[0x410000] == (cut < 7 ? 0x55 : 0xFF));
    s_shutdown = NULL;
    memset(mdfw_flash + s_at, 0xFF, 3 * FLASH_SECTOR_SIZE);
    mdfw_flash[0x410000] = 0xFF;
  }
  static const char *wrong[] = {"flash.cut=0", "flash.cut=", "flash.cut=-1", "flash.cut=2x"};
  for (unsigned n = 0; n < count_of(wrong); n++) {
    start(fw_write, wrong[n]);
    CHECK(s_end_code == EMUMD2600_END_FAULT);
    stop();
  }
}

/* ---- The watchdog's delay ----------------------------------------------- */

static volatile unsigned s_loops;
static void fw_delay(void) {
  romemul_start(s_rom);
  if (!watchdog_caused_reboot()) {
    watchdog_hw->scratch[4] = 4;
    watchdog_hw->scratch[5] = 5;
    watchdog_reboot(0, 0, 5);
  }
  for (;;) {
    sleep_ms(1);
    s_loops++;
  }
}
static void check_delay(void) {
  s_rom[0] = 0x77;
  s_loops = 0;
  start(fw_delay, "");
  console_until_us(4900);
  CHECK(console_read(0x1000) == 0x77 && s_loops == 4 && !watchdog_caused_reboot());
  for (int i = 0; i < 200; i++) console_cycle(0x80, 0, 0);
  CHECK(console_cycle(0x1000, 0, 0).drive == 0);
  for (int i = 0; i < 9500; i++) console_cycle(0x80, 0, 0);
  CHECK(console_read(0x1000) == 0x77 && mdfw_time_us() < 1000);
  CHECK(watchdog_caused_reboot() && watchdog_hw->reason == 1);
  CHECK(watchdog_hw->scratch[4] == 0 && watchdog_hw->scratch[5] == 5);
  stop();
}

/* It is put off as long as watchdog_update() is called. */
static void fw_update(void) {
  romemul_start(s_rom);
  if (watchdog_caused_reboot()) {
    for (;;) sleep_ms(1000);
  }
  watchdog_reboot(0, 0, 5);
  for (s_loops = 0; s_loops < 20; s_loops++) {
    sleep_ms(1);
    watchdog_update();
  }
  for (;;) sleep_ms(1000);
}
/* The delay ends while the board is still alone. */
static uint32_t s_alone;
static void fw_alone(void) {
  if (watchdog_caused_reboot()) {
    romemul_start(s_rom);
  } else {
    watchdog_reboot(0, 0, 5);
  }
  for (;;) {
    sleep_ms(1000);
    s_alone++;
  }
}

/* From a timer's callback it does not come back, and nothing runs after it. */
static volatile unsigned s_after;
static bool on_reboot(repeating_timer_t *rt) {
  (void)rt;
  watchdog_reboot(0, 0, 0);
  s_after++;
  return true;
}
static bool on_later(repeating_timer_t *rt) {
  (void)rt;
  s_after++;
  gpio_put(4, 1);
  return true;
}
static repeating_timer_t s_later;
static void fw_callback(void) {
  if (watchdog_caused_reboot()) {
    romemul_start(s_rom);
    for (;;) sleep_ms(1000);
  }
  gpio_init(4);
  gpio_set_dir(4, GPIO_OUT);
  add_repeating_timer_us(-2000, on_reboot, NULL, &s_timer);
  add_repeating_timer_us(-2000, on_later, NULL, &s_later);
  if (!mdfw_option("alone")) romemul_start(s_rom);
  for (;;) sleep_ms(1000);
}

static void check_reboots(void) {
  start(fw_update, "");
  console_until_us(24900);
  CHECK(s_loops == 20 && !watchdog_caused_reboot());
  for (int i = 0; i < 12000; i++) console_cycle(0x80, 0, 0);
  CHECK(watchdog_caused_reboot());
  stop();

  start(fw_alone, "");
  CHECK(mdfw_powered_us() >= 12990 && mdfw_powered_us() < 13010);
  CHECK(console_read(0x1000) == 0x77);
  stop();

  s_after = 0;
  start(fw_callback, "");
  console_until_us(1900);
  for (int i = 0; i < 9000; i++) {
    const emumd2600_answer_t a = console_cycle(0x1000, 0, 0);
    if (i > 200) CHECK(a.drive == 0);
  }
  for (int i = 0; i < 1000; i++) console_cycle(0x80, 0, 0);
  CHECK(console_read(0x1000) == 0x77 && s_after == 0 && !s_end_code);
  CHECK(watchdog_hw->reason == 2 && variable("mdfw.emul_led_changes") == 0);
  stop();
  /* In a WSYNC, whose other cycles are still run. */
  start(fw_callback, "");
  s_bus_cycle += 20000;
  console_cycle(0x80, 0, 0);
  CHECK(console_read(0x1000) == 0x77 && s_after == 0);
  stop();
  start(fw_callback, "alone");
  CHECK(console_read(0x1000) == 0x77 && s_after == 0);
  stop();
}

int main(void) {
  check_booster(); /* first: the flash is read once */
  check_power_cut();
  check_pins();
  check_buttons();
  check_script();
  check_other_ways();
  check_poll();
  check_leds();
  check_delay();
  check_reboots();
  return test_result("board_test");
}
