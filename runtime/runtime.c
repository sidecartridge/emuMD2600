/*
 * Copyright (C) 2026 Neil Rackett
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: runtime.c
 * Description: The plugin side: the emumd2600_plugin_v1 entry point
 *              (emumd2600_plugin.h) wrapped around a firmware's mdfw_app
 *              (mdfw.h). Each bus cycle of the 6507 moves the clock on, is
 *              answered by the engine's model (engine.c), and then the
 *              firmware's cores have their turns (turns.c).
 */

#include <dlfcn.h>
#include <setjmp.h>
#include <stdarg.h>

#include "durations.h"
#include "engine.h"
#include "image.h"
#include "mdfw.h"
#include "pico.h"
#include "runtime.h"
#include "shim/pico/runtime_init.h" /* by its path: a project may have one of its own */
#include "turns.h"

/* ------------------------------------------------------------------ */
/* State                                                                */
/* ------------------------------------------------------------------ */

static const emumd2600_host_t *s_host;
static bool s_on, s_ended, s_reboot_pending;
static uint64_t s_boot_at MDFW_KEEP;      /* pending: the cycle the board is back */
static bool s_shut;                       /* its shutdown() has run, for that */
static bool s_change;                     /* the other image is to run now */
static bool s_count_contentions; /* and do not end the run */
static bool s_started; /* init is over, and it returned s_init_rc */
static int s_init_rc;

static char s_options[4096];
static char s_sd_root[1024];

/* The first image's, that of the .mdfw the emulator loads; the second is given
 * it. */
static mdfw_board_t s_board MDFW_KEEP = {.app_uuid = MDFW_UUID};
mdfw_board_t *mdfw_board MDFW_KEEP = &s_board;
/* In the first image: the second one, Booster's, if there is one. */
static const mdfw_image_t *s_booster MDFW_KEEP;

bool mdfw_runtime_halted(void) { return s_ended || s_reboot_pending || s_change; }

/* ------------------------------------------------------------------ */
/* Logging                                                              */
/* ------------------------------------------------------------------ */

static char s_line[1024];
static size_t s_line_len;

/* Collect text into whole lines: DPRINTF output often arrives in pieces. */
static void log_text(const char *text) {
  for (const char *p = text; *p; p++) {
    if (*p == '\n' || s_line_len == sizeof(s_line) - 1) {
      s_line[s_line_len] = 0;
      if (s_host && s_host->log) {
        char out[1100];
        snprintf(out, sizeof(out), "%s: %s", mdfw_app.name ? mdfw_app.name : "MD",
                 s_line);
        s_host->log(out);
      } else {
        fprintf(stderr, "%s\n", s_line);
      }
      s_line_len = 0;
      if (*p == '\n') continue;
    }
    if (*p != '\r') s_line[s_line_len++] = *p;
  }
}

static void log_v(const char *fmt, va_list ap) {
  char buf[2048];
  vsnprintf(buf, sizeof(buf), fmt, ap);
  log_text(buf);
}

/* A last line that the firmware did not end. */
static void log_end(void) {
  if (s_line_len) log_text("\n");
}

void mdfw_runtime_print(const char *text) { log_text(text); }

void mdfw_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  log_v(fmt, ap);
  va_end(ap);
  /* mdfw_log is for whole messages; end the line if the caller did not. */
  if (fmt[0] && fmt[strlen(fmt) - 1] != '\n') log_text("\n");
}

bool mdfw_verbose(void) { return s_host && s_host->verbose; }

void mdfw_debug(const char *fmt, ...) {
  if (!mdfw_verbose()) return;
  va_list ap;
  va_start(ap, fmt);
  log_v(fmt, ap);
  va_end(ap);
}

/* The first one is what the report says. */
static void end_run(int code, const char *why) {
  log_end();
  s_ended = true;
  if (s_host && s_host->end_run) s_host->end_run(code, why);
}

static void fault_v(int code, const char *what, const char *fmt, va_list ap) {
  char why[500];
  const int n = snprintf(why, sizeof(why), "%s", what);
  vsnprintf(why + n, sizeof(why) - (size_t)n, fmt, ap);
  mdfw_log("%s", why);
  end_run(code, why);
}

void mdfw_runtime_fault(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fault_v(EMUMD2600_END_FAULT, "", fmt, ap);
  va_end(ap);
}

/* On the emulator's thread (a timer's callback) a panic leaves the bus call.
 * _setjmp, as macOS's setjmp makes system calls, and this is once a cycle. */
/* Kept across a reboot, which happens inside one. */
static jmp_buf s_leave MDFW_KEEP;
static bool s_can_leave MDFW_KEEP;

static __attribute__((noreturn)) void leave(void) {
  if (mdfw_turn_self() != MDFW_CONSOLE) mdfw_wait_forever();
  if (s_can_leave) _longjmp(s_leave, 1);
  abort();
}

void panic(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fault_v(EMUMD2600_END_FAULT, "panic: ", fmt, ap);
  va_end(ap);
  leave();
}

static bool s_power_gone; /* shutdown() is not called */
void mdfw_runtime_power_cut(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  s_power_gone = true;
  fault_v(EMUMD2600_END_POWER_CUT, "the power was cut ", fmt, ap);
  va_end(ap);
  leave();
}

void poweronHostJump(uint32_t stackTop, uint32_t resetHandler) {
  char why[120];
  snprintf(why, sizeof(why), "the app entered Booster (stack 0x%08x, reset 0x%08x)",
           (unsigned)stackTop, (unsigned)resetHandler);
  mdfw_log("%s", why);
  if (s_booster) {
    s_change = true;
    leave();
  }
  end_run(EMUMD2600_END_BOOSTER, why);
  leave();
}

/* ------------------------------------------------------------------ */
/* Options                                                              */
/* ------------------------------------------------------------------ */

const char *mdfw_option(const char *key) {
  static char value[1024];
  const size_t klen = strlen(key);
  const char *p = s_options;
  /* The last one given wins; a bare "key" means "1". They come one per
   * line, or separated by semicolons, so either ends one. */
  const char *found = NULL;
  size_t found_len = 0;
  for (uint64_t one = 1; *p; one <<= 1) {
    const size_t len = strcspn(p, "\n;");
    const char *eol = p[len] ? p + len : NULL;
    if (len > klen && p[klen] == '=' && strncmp(p, key, klen) == 0) {
      found = p + klen + 1;
      found_len = len - klen - 1;
      mdfw_board->options_read |= one;
    } else if (len == klen && strncmp(p, key, klen) == 0) {
      found = "1";
      found_len = 1;
      mdfw_board->options_read |= one;
    }
    p += len + (eol ? 1 : 0);
  }
  if (!found) return NULL;
  if (found_len >= sizeof(value)) found_len = sizeof(value) - 1;
  memcpy(value, found, found_len);
  value[found_len] = 0;
  return value;
}

/* Neither image asked for it: misspelt, or for something that did not happen.
 * Once, with the library's end, as a power-off may not be the run's. The host
 * is no longer there. */
__attribute__((destructor)) static void unread_options(void) {
  if (mdfw_board != &s_board) return; /* the app's says it for both */
  const char *p = s_options;
  for (int i = 0; *p && i < 64; i++) {
    const size_t len = strcspn(p, "\n;");
    if (len && !(s_board.options_read >> i & 1u)) {
      fprintf(stderr, "%s: warning: nothing read the option %.*s\n",
              mdfw_app.name ? mdfw_app.name : "MD", (int)len, p);
    }
    p += len + (p[len] ? 1 : 0);
  }
}

int mdfw_option_int(const char *key, int def) {
  const char *v = mdfw_option(key);
  if (!v || !*v) return def;
  char *end = NULL;
  const long n = strtol(v, &end, 0);
  return (end && *end == 0) ? (int)n : def;
}

const char *mdfw_sd_root(void) { return s_sd_root; }
const char *mdfw_app_uuid(void) { return mdfw_board->app_uuid; }

/* ------------------------------------------------------------------ */
/* The firmware                                                         */
/* ------------------------------------------------------------------ */

/* Replaced by runtime/wifi in a firmware built with Wi-Fi. */
__attribute__((weak)) void mdfw_runtime_async_turn(void) {}
__attribute__((weak)) void mdfw_runtime_wifi_pace(uint64_t now_us) { (void)now_us; }
__attribute__((weak)) void mdfw_runtime_wifi_power_off(void) {}
/* And by runtime/bluepad32 in one built with Bluetooth. */
__attribute__((weak)) void mdfw_runtime_bt_poll(void) {}
__attribute__((weak)) void mdfw_runtime_bt_power_off(void) {}

/* pico/runtime_init.h's, in their order. A constructor adds each, as the .mdfw is
 * loaded, so the list is in what a reboot finds in the RAM. */
static mdfw_initializer_t *s_initializers;
void mdfw_add_initializer(mdfw_initializer_t *initializer) {
  mdfw_initializer_t **at = &s_initializers;
  while (*at && strcmp((*at)->priority, initializer->priority) <= 0) at = &(*at)->next;
  initializer->next = *at;
  *at = initializer;
}
void mdfw_runtime_initialize(int core) {
  for (const mdfw_initializer_t *i = s_initializers; i; i = i->next) {
    if (core == 0 || i->priority[0] == 'Z') i->run();
  }
}

/* Core 0: all of the firmware's main(). */
static void core0(void) {
  mdfw_runtime_initialize(0);
  s_init_rc = mdfw_app.init ? mdfw_app.init() : 0;
  s_started = true;
  if (s_init_rc != 0) {
    mdfw_log("the firmware did not start (%d)", s_init_rc);
    return;
  }
  if (mdfw_app.main) {
    mdfw_app.main();
    mdfw_log("the firmware's main() returned");
    return;
  }
  while (mdfw_app.poll) {
    if (!mdfw_app.poll()) {
      mdfw_idle(MDFW_POLL_APP);
    } else if (mdfw_app.after_poll) {
      mdfw_app.after_poll();
    }
  }
}

/* What is not a core's, as often as a line of the picture. */
#define BACKGROUND_CYCLES 64u
#define PACE_CYCLES (1u << 14)
static void background(void) {
  if (mdfw_cycle() % BACKGROUND_CYCLES || mdfw_runtime_halted() ||
      mdfw_runtime_irqs_off()) {
    return;
  }
  mdfw_runtime_async_turn();
  if (mdfw_app.main && mdfw_app.poll && s_started) mdfw_app.poll();
  mdfw_time_interrupted();
  if (mdfw_cycle() % PACE_CYCLES == 0) mdfw_runtime_wifi_pace(mdfw_time_us());
}

/* The firmware starts: from power-on, from its own reboot, or after the other
 * image. */
typedef enum { COLD, REBOOT, CHANGE } start_t;
static void boot(const emumd2600_host_t *host, start_t start) {
  const bool cold = start == COLD;
  mdfw_runtime_ram_power_on(); /* first, before anything is set */
  s_host = host;
  snprintf(s_options, sizeof(s_options), "%s", host->options ? host->options : "");
  snprintf(s_sd_root, sizeof(s_sd_root), "%s", host->sd_dir ? host->sd_dir : "");
  /* No folder is no card. No trailing slash: firmware paths start with one. */
  size_t n = strlen(s_sd_root);
  while (n > 1 && s_sd_root[n - 1] == '/') s_sd_root[--n] = 0;

  /* What a test built as one program still holds from its last run. */
  s_power_gone = s_ended = s_reboot_pending = s_change = s_started = s_shut = false;
  if (cold) mdfw_board->reboot_at = MDFW_NEVER; /* a watchdog counts on in the other image */
  s_init_rc = 0;
  const char *contention = mdfw_option("contention");
  s_count_contentions = contention && strcmp(contention, "count") == 0;
  mdfw_turns_power_on(host->clock_hz, mdfw_option_int("every_cycle", 0) != 0, cold);
  if (cold) mdfw_runtime_random_seed(host->seed);
  /* The other image used that RAM for its own. */
  if (start != REBOOT) mdfw_runtime_ram_noise(host->seed + mdfw_board->changes);
  if (mdfw_runtime_ram_incomplete()) mdfw_runtime_fault("the firmware's variables could not all be saved");
  mdfw_engine_reset();
  mdfw_time_power_on(cold);
  mdfw_runtime_pins_power_on(cold);
  mdfw_runtime_watchdog_power_on(cold);
  mdfw_runtime_flash_power_on();
  mdfw_runtime_fatfs_reset();
  s_on = true;
  mdfw_core_start(0, core0);
}

static void shut_down(void) {
  if (!s_on) return;
  if (!s_can_leave) mdfw_runtime_flash_no_cut();
  if (mdfw_app.shutdown && !s_power_gone && !s_shut) mdfw_app.shutdown();
  log_end();
  s_on = false;
  mdfw_core_stop(0);
  mdfw_runtime_multicore_stop();
  mdfw_runtime_bt_power_off();
  mdfw_runtime_wifi_power_off();
  mdfw_runtime_timers_reset();
  /* At the end of the run the files are closed, so that a test finds them whole. */
  mdfw_runtime_fatfs_forget(s_power_gone || s_change || s_reboot_pending);
  mdfw_runtime_fatfs_reset();
  mdfw_runtime_flash_power_off();
  mdfw_time_reset();
}

/* The board stops, and lets the bus and its pins go. It serves again after
 * 8 ms, whatever starts, unless mdfw.ini says another time: 6.4 and 8.0 ms were
 * measured on the bench, and a start may take longer. The firmware's own start
 * takes no time here, so all of it is before that. */
static void reboot_now(void) {
  mdfw_board->reboot_at = MDFW_NEVER;
  s_reboot_pending = true;
  mdfw_runtime_watchdog_fired(mdfw_board->reboot_delay != 0);
  s_boot_at = mdfw_cycle() + mdfw_board->boot;
  mdfw_engine_reset();
  mdfw_runtime_pins_reset();
}

/* watchdog_reboot(): comes back only if there is a delay. */
void mdfw_runtime_reboot(uint32_t delay_ms) {
  mdfw_log("the firmware asked for a reboot");
  mdfw_board->reboot_delay = (uint64_t)mdfw_clock_hz() * delay_ms / 1000u;
  if (delay_ms) {
    mdfw_board->reboot_at = mdfw_cycle() + mdfw_board->reboot_delay;
    return;
  }
  reboot_now();
  leave();
}

/* watchdog_update(). */
void mdfw_runtime_reboot_later(void) {
  if (mdfw_board->reboot_at != MDFW_NEVER) mdfw_board->reboot_at = mdfw_cycle() + mdfw_board->reboot_delay;
}

static void reboot_if_asked(void) {
  if (s_ended || s_change) return; /* the jump was first */
  if (!s_reboot_pending && mdfw_cycle() >= mdfw_board->reboot_at) reboot_now();
  if (!s_reboot_pending || mdfw_cycle() < s_boot_at) return;
  if (mdfw_board != &s_board) { /* the slot's image starts, never Booster */
    s_change = true;
    return;
  }
  const emumd2600_host_t *host = s_host;
  shut_down();
  boot(host, REBOOT);
}

/* ------------------------------------------------------------------ */
/* This image's part of a run                                           */
/* ------------------------------------------------------------------ */

/* The board has the console's power before the 6507 reads its first byte:
 * it runs alone until it serves, or for this long. With a [time] section, until
 * a cold console reads it, and it has to serve by then. */
#define ALONE_SECONDS 2u

/* The jump was taken: its shutdown() runs here and not in shut_down(), as the
 * run may end in it, and then the other image never starts. */
static bool gives_way(void) {
  if (!s_change) return false;
  s_shut = true;
  s_can_leave = true;
  if (mdfw_app.shutdown && _setjmp(s_leave) == 0) mdfw_app.shutdown();
  s_can_leave = false;
  if (s_ended) s_change = false;
  return s_change;
}

static bool image_alone(int *rc) {
  s_can_leave = true;
  (void)_setjmp(s_leave); /* a callback's reboot comes back here, and goes on */
  if (!s_ended) {
    const bool timed = mdfw_board->console_at != MDFW_NEVER;
    const uint64_t limit = timed ? mdfw_board->console_at : (uint64_t)mdfw_clock_hz() * ALONE_SECONDS;
    for (;;) {
      reboot_if_asked();
      mdfw_turns_run();
      if (s_change) break;
      const bool again = s_reboot_pending && !s_ended;
      if (!again && (s_ended || s_init_rc != 0 || (mdfw_engine_live() && !timed))) break;
      uint64_t next = again ? s_boot_at : mdfw_turns_next();
      if (!again && next > mdfw_board->reboot_at) next = mdfw_board->reboot_at;
      const uint64_t step = (mdfw_cycle() / BACKGROUND_CYCLES + 1u) * BACKGROUND_CYCLES;
      if (!again && next > step) next = step;
      mdfw_turns_set_cycle(next < limit ? next : limit);
      if (next >= limit) break;
      background();
    }
    if (timed && !s_change && !s_ended && s_init_rc == 0 && (!mdfw_engine_live() || !limit)) {
      mdfw_runtime_fault("the board does not serve yet when a cold console reads its first byte, "
                         "%u us after main() began", (unsigned)mdfw_time_us());
    }
  }
  s_can_leave = false;
  *rc = s_init_rc;
  return !gives_way();
}

/* The 6507 and the board would both drive the bus. */
static void contention(uint16_t addr) {
  mdfw_board->contentions++;
  if (s_count_contentions) return;
  char why[100];
  snprintf(why, sizeof(why), "the 6507 wrote to $%04X, which the board drives", 0xE000u | addr);
  mdfw_log("%s", why);
  end_run(EMUMD2600_END_CONTENTION, why);
}

static void hash(uint64_t v) {
  mdfw_board->served = (mdfw_board->served ^ v) * 0x100000001B3u;
}

/* The answer outlives a callback that leaves (leave()). */
static emumd2600_answer_t s_answer MDFW_KEEP;

/* The cycle's answer, and what the pins have with it. */
static void answer(const emumd2600_cycle_t *c) {
  s_answer = mdfw_engine_answer();
  /* In a write to the cartridge, the 6507's; in a stuffed one, what it leaves. */
  const uint8_t drive = c->write && c->addr >= 0x1000 ? 0 : s_answer.drive;
  mdfw_engine_set_data((s_answer.data & drive) | (c->data & (uint8_t)~drive));
}

/* False: the other image has the rest of them. */
static bool cycles_until(const emumd2600_cycle_t *c) {
  /* In a WSYNC the 6507 stops with its next read already on the port, for all
   * the cycles until this one; the firmware runs in them. */
  for (uint64_t last = c->cycle + mdfw_board->ahead; mdfw_cycle() < last;) {
    reboot_if_asked();
    if (s_change) return false;
    mdfw_turns_set_cycle(mdfw_cycle() + 1u);
    mdfw_engine_cycle(c->addr);
    if (mdfw_engine_stuffed() && c->write) mdfw_board->stuffed_writes++;
    mdfw_engine_switched();
    /* The byte is taken before what the cores do in this cycle, but for a
     * switch to another bank. */
    if (mdfw_cycle() == last) {
      answer(c);
      if (c->addr >= 0x1000 && !c->write && !mdfw_engine_live()) mdfw_board->dark_reads++;
    } else {
      const emumd2600_answer_t now = mdfw_engine_answer();
      if (now.drive == 0xFF) mdfw_engine_set_data(now.data);
    }
    mdfw_turns_run();
    if (mdfw_engine_switched() && mdfw_cycle() == last) answer(c);
    background();
  }
  if (c->write && c->addr >= 0x1000 && s_answer.drive) contention(c->addr);
  if (!c->write && c->addr >= 0x1000) mdfw_time_taken(c->addr);
  hash(c->cycle << 29 ^ (uint64_t)c->addr << 16 ^ (uint64_t)s_answer.data << 8 ^ s_answer.drive);
  return true;
}

static bool image_bus(const emumd2600_cycle_t *c, emumd2600_answer_t *a) {
  *a = s_answer = (emumd2600_answer_t){0, 0};
  if (!s_on) return true;
  bool done = true;
  s_can_leave = true;
  /* After a callback's reboot the rest of the cycles are still to run. */
  if (_setjmp(s_leave) == 0 || !s_ended) {
    done = cycles_until(c);
    *a = s_answer;
  }
  s_can_leave = false;
  return done || !gives_way();
}

/* Its RAM is saved before a script can write it. */
static void image_load(void) { mdfw_runtime_ram_power_on(); }

static void image_start(const emumd2600_host_t *host, mdfw_board_t *board) {
  mdfw_board = board;
  mdfw_runtime_flash_given();
  boot(host, CHANGE);
}

/* mdfw.ini's variables, in one list (variables.c), and room for `more`. */
static emumd2600_variable_t *variables(size_t more, size_t *n) {
  *n = 0;
  for (size_t t = 0; mdfw_variable_tables[t]; t++) {
    for (const emumd2600_variable_t *v = mdfw_variable_tables[t]; v->name; v++) ++*n;
  }
  emumd2600_variable_t *all = calloc(*n + more + 1u, sizeof(*all));
  if (!all) return NULL;
  *n = 0;
  for (size_t t = 0; mdfw_variable_tables[t]; t++) {
    for (const emumd2600_variable_t *v = mdfw_variable_tables[t]; v->name; v++) all[(*n)++] = *v;
  }
  return all;
}

__attribute__((visibility("default"))) const mdfw_image_t *mdfw_image_v1(void) {
  static mdfw_image_t image MDFW_KEEP = {
      .version = MDFW_IMAGE_VERSION,
      .flash = mdfw_flash,
      .load = image_load,
      .start = image_start,
      .alone = image_alone,
      .bus = image_bus,
      .stop = shut_down,
  };
  size_t n;
  if (!image.variables) image.variables = variables(0, &n);
  return &image;
}

/* ------------------------------------------------------------------ */
/* Two images (image.h)                                                 */
/* ------------------------------------------------------------------ */

static void *s_library MDFW_KEEP;
static emumd2600_plugin_t s_plugin MDFW_KEEP;

static const mdfw_image_t *running(void) {
  return s_board.in_booster ? s_booster : mdfw_image_v1();
}

/* The report's: this image's, the board's, and Booster's with its name before
 * them. */
static const emumd2600_variable_t *all_variables(void) {
  const emumd2600_variable_t board[] = {
      {"mdfw.contentions", &s_board.contentions, sizeof(s_board.contentions)},
      {"mdfw.served", &s_board.served, sizeof(s_board.served)},
      {"mdfw.stuffed_writes", &s_board.stuffed_writes, sizeof(s_board.stuffed_writes)},
      {"mdfw.dark_reads", &s_board.dark_reads, sizeof(s_board.dark_reads)},
      {"mdfw.declared_time", &s_board.declared_time, sizeof(s_board.declared_time)},
      {"mdfw.flash_writes", &s_board.flash_writes, sizeof(s_board.flash_writes)},
      {"mdfw.slot", &s_board.slot, sizeof(s_board.slot)},
      {"mdfw.emul_led", &s_board.leds[0].on, sizeof(s_board.leds[0].on)},
      {"mdfw.emul_led_changes", &s_board.leds[0].changes, sizeof(s_board.leds[0].changes)},
      {"mdfw.vol_led", &s_board.leds[1].on, sizeof(s_board.leds[1].on)},
      {"mdfw.vol_led_changes", &s_board.leds[1].changes, sizeof(s_board.leds[1].changes)},
      {"mdfw.buttons", &s_board.buttons, sizeof(s_board.buttons)},
      /* With Booster only. */
      {"mdfw.in_booster", &s_board.in_booster, sizeof(s_board.in_booster)},
      {"mdfw.changes", &s_board.changes, sizeof(s_board.changes)}};
  const size_t boards = count_of(board) - (s_booster ? 0 : 2);
  size_t theirs = 0, n;
  while (s_booster && s_booster->variables[theirs].name) theirs++;
  emumd2600_variable_t *all = variables(boards + theirs, &n);
  if (!all) return NULL;
  for (size_t i = 0; i < boards; i++) all[n++] = board[i];
  for (size_t i = 0; i < theirs; i++) {
    static const char prefix[] = "booster.";
    const emumd2600_variable_t *v = &s_booster->variables[i];
    char *name = malloc(sizeof(prefix) + strlen(v->name));
    if (!name) return NULL;
    strcat(strcpy(name, prefix), v->name);
    all[n++] = (emumd2600_variable_t){name, v->at, v->size};
  }
  return all;
}

/* NULL, or what is wrong. */
static const char *load_booster(const char *path) {
  if (s_booster) return NULL; /* it stays, as the report has its variables */
  s_library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  if (!s_library) return dlerror();
  const mdfw_image_entry_t entry = (mdfw_image_entry_t)dlsym(s_library, MDFW_IMAGE_ENTRY);
  if (!entry) return "it is no .mdfw, or one from before v1.2.0: build it again with this emuMD2600";
  const mdfw_image_t *image = entry();
  if (image->version != MDFW_IMAGE_VERSION) {
    return "it was built with another emuMD2600: build both with the same one";
  }
  if (image == mdfw_image_v1()) return "it is the app's own .mdfw";
  if (!image->variables) return "no memory";
  image->load();
  s_booster = image;
  s_plugin.variables = all_variables();
  return s_plugin.variables ? NULL : "no memory";
}

/* The emulator closes this library: the other one goes with it. */
__attribute__((destructor)) static void unload_booster(void) {
  if (s_library) dlclose(s_library);
}

/* Only one image is on the board. The flash goes from one to the other, as each
 * has it at its own address, where its symbols are (memory.c). */
static void change_image(const emumd2600_host_t *host) {
  const mdfw_image_t *from = running();
  from->stop();
  s_board.in_booster ^= 1;
  s_board.changes++;
  const mdfw_image_t *to = running();
  memcpy(to->flash, from->flash, MDFW_FLASH_BYTES);
  to->start(host, &s_board);
  if (s_board.in_booster || !MDFW_UUID[0]) return;
  const char *app = mdfw_runtime_flash_boot_app();
  if (app && strcmp(app, MDFW_UUID) != 0) {
    mdfw_runtime_fault("Booster launched the app %.36s, and this one is " MDFW_UUID, app);
  }
}

/* ------------------------------------------------------------------ */
/* The plugin interface                                                 */
/* ------------------------------------------------------------------ */

static void plugin_power_off(void) {
  running()->stop();
  if (!s_board.in_booster) return;
  memcpy(mdfw_flash, s_booster->flash, MDFW_FLASH_BYTES);
  s_board.in_booster = 0;
}

static int plugin_power_on(const emumd2600_host_t *host, uint64_t cycle) {
  if (!host || host->abi != EMUMD2600_PLUGIN_ABI) return -1;
  s_board.contentions = s_board.served = 0;
  s_board.dark_reads = s_board.changes = 0;
  s_board.declared_time = 0;
  s_board.flash_writes = s_board.stuffed_writes = 0;
  boot(host, COLD);
  const char *path = mdfw_option("booster");
  if (path && *path) {
    const char *wrong = load_booster(path);
    if (wrong) {
      mdfw_log("Booster's image, %s: %s", path, wrong);
      plugin_power_off();
      return -1;
    }
    mdfw_runtime_flash_booster();
  }
  int rc;
  while (!running()->alone(&rc)) change_image(host);
  if (rc != 0) {
    plugin_power_off();
    return rc;
  }
  s_board.ahead = mdfw_cycle() + 1u - cycle;
  return 0;
}

static emumd2600_answer_t plugin_bus(const emumd2600_cycle_t *c) {
  emumd2600_answer_t a;
  while (!running()->bus(c, &a)) change_image(s_host);
  return a;
}

__attribute__((visibility("default"))) const emumd2600_plugin_t *emumd2600_plugin_v1(void) {
  if (s_plugin.abi) return &s_plugin;
  s_plugin = (emumd2600_plugin_t){
      .abi = EMUMD2600_PLUGIN_ABI,
      .name = mdfw_app.name ? mdfw_app.name : "unnamed firmware",
      .version = mdfw_app.version ? mdfw_app.version : "",
      .power_on = plugin_power_on,
      .power_off = plugin_power_off,
      .bus = plugin_bus,
      .variables = all_variables(),
  };
  return &s_plugin;
}
