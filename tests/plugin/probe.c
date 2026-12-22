/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: probe.c
 * Description: The least a .mdfw can be: it serves a 4 KB ROM file and
 *              writes down the bus cycles it is shown. No firmware and no
 *              runtime, so what fails with it is Stella's side.
 *
 * Options: rom=FILE     what it serves (required)
 *          trace=FILE   the first 2000 cycles: cycle, address, data, r or w
 *          mode=bus     the answers bus.asm expects
 *          flip=N       one wrong bit: the lowest of the ROM's byte N
 *          mode=drive   it also drives the bus in a write to $1000 and up,
 *                       which ends the run
 *          mode=end     it ends the run at cycle 100000, from another thread
 *          mode=code4   it ends the run with a code it may not use, and a
 *                       reason that is not UTF-8
 *          mode=nostart it refuses to start
 *          mode=once    it refuses to start again
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emumd2600_plugin.h"

#ifndef PROBE_ABI
#define PROBE_ABI EMUMD2600_PLUGIN_ABI
#endif

static const emumd2600_host_t *host;
static uint8_t rom[4096];
static char mode[16];
static FILE *trace;
static int traced;
static uint64_t next;

static int option(const char *key, char *value, size_t size) {
  const size_t n = strlen(key);
  for (const char *p = host->options; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
    if (strncmp(p, key, n) == 0 && p[n] == '=') {
      snprintf(value, size, "%.*s", (int)strcspn(p + n + 1, "\n"), p + n + 1);
      return 1;
    }
  }
  value[0] = '\0';
  return 0;
}

static int power_on(const emumd2600_host_t *h, uint64_t cycle) {
  char path[1024], line[200];
  host = h;
  next = cycle;
  snprintf(line, sizeof line, "power on: cycle %llu, clock %u, seed %u",
           (unsigned long long)cycle, h->clock_hz, h->seed);
  h->log(line);
  option("mode", mode, sizeof mode);
  if (strcmp(mode, "nostart") == 0 || (strcmp(mode, "once") == 0 && cycle > 0)) return 1;
  if (option("trace", path, sizeof path)) {
    trace = fopen(path, cycle == 0 ? "w" : "a");
    traced = 0;
    if (trace) fprintf(trace, "power on %llu\n", (unsigned long long)cycle);
  }
  option("rom", path, sizeof path);
  FILE *f = fopen(path, "rb");
  if (!f || fread(rom, 1, sizeof rom, f) != sizeof rom) {
    h->log("no 4 KB ROM: rom=FILE");
    if (f) fclose(f);
    return 1;
  }
  fclose(f);
  if (option("flip", path, sizeof path)) rom[atoi(path) & 0xFFF] ^= 1;
  return 0;
}

static void power_off(void) {
  if (trace) fclose(trace);
  trace = NULL;
  host->log("power off");
}

static void *end_it(void *arg) {
  (void)arg;
  host->end_run(16, "the probe was asked to");
  host->end_run(17, "only the first call counts");
  return NULL;
}

static emumd2600_answer_t bus(const emumd2600_cycle_t *c) {
  emumd2600_answer_t a = {0, 0};
  if (trace && traced < 2000) {
    fprintf(trace, "%llu %04X %02X %c\n", (unsigned long long)c->cycle, c->addr, c->data,
            c->write ? 'w' : 'r');
    traced++;
  }
  if (c->cycle < next) host->end_run(EMUMD2600_END_FAULT, "the cycle did not grow");
  next = c->cycle + 1;
  if (strcmp(mode, "code4") == 0) host->end_run(4, "caf\xe9");
  if (strcmp(mode, "end") == 0 && c->cycle >= 100000) {
    pthread_t t;
    pthread_create(&t, NULL, end_it, NULL);
    pthread_join(t, NULL);
  }
  if (c->write) {
    if (c->addr >= 0x1000) {
      if (strcmp(mode, "drive") == 0)
        host->end_run(EMUMD2600_END_CONTENTION, "the board and the 6507 both drove the bus");
    } else if (strcmp(mode, "bus") == 0 && c->addr == 0x90) {
      a = (emumd2600_answer_t){0x00, 0xF0}; /* its ones pulled low */
    }
    return a;
  }
  if (c->addr < 0x1000) return a;
  if (strcmp(mode, "bus") == 0) {
    if (c->addr == 0x1800) return a;
    if (c->addr == 0x1900) return (emumd2600_answer_t){0x3C, 0xFF};
    if (c->addr == 0x1A00) return (emumd2600_answer_t){0x05, 0x0F};
  }
  return (emumd2600_answer_t){rom[c->addr & 0xFFF], 0xFF};
}

__attribute__((visibility("default"))) const emumd2600_plugin_t *emumd2600_plugin_v1(void) {
  static uint8_t one = 0xFE;
  static uint32_t four = 0x12345678;
  static uint8_t some[] = {1, 2, 3};
  static const emumd2600_variable_t variables[] = {
      {"one", &one, 1}, {"four", &four, 4}, {"next", &next, 8}, {"some", some, 3},
      {NULL, NULL, 0}};
  static const emumd2600_plugin_t plugin = {
      .abi = PROBE_ABI,
      .name = "Probe",
      .version = "v1",
      .power_on = power_on,
      .power_off = power_off,
      .bus = bus,
      .variables = variables,
  };
  return &plugin;
}
