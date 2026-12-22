/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: ram.c
 * Description: The firmware's RAM across a reboot. An RP2350 starts each
 *              boot from cleared RAM, but here a reboot or a power cycle
 *              runs the same loaded .mdfw again, whose variables still
 *              hold what the last run left in them. So the first
 *              power-on saves the .mdfw's writable data, and every one
 *              after puts it back: all of it but flash, which the real
 *              part keeps too, and what is marked MDFW_KEEP (the
 *              watchdog's scratch registers, the runtime's clock and its
 *              locks).
 *
 *              __uninitialized_ram is kept too, as the real one keeps it
 *              through a watchdog's reboot. After a power-on it holds noise
 *              (from the run's seed), never zeros.
 *
 *              Only in a .mdfw, loaded as Stella loads it. A test built
 *              as one program has its own variables in the same image,
 *              and they would be put back with the firmware's.
 */
#ifndef __APPLE__
#define _GNU_SOURCE /* dl_iterate_phdr */
#endif

#include <stdlib.h>
#include <string.h>

#ifdef __APPLE__
#include <dlfcn.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#else
#include <link.h>
#endif

#include "mdfw.h"
#include "runtime.h"

#define MAX_RANGES 64

typedef struct {
  uint8_t *at;
  size_t len;
  uint8_t *saved;
} range_t;

/* This file's own state is the one thing that must not go back. */
static range_t s_ranges[MAX_RANGES] MDFW_KEEP;
static int s_count MDFW_KEEP;
static bool s_saved MDFW_KEEP;

/* What is never put back: flash, and (on Linux, where it sits among the
 * rest) the MDFW_KEEP section. */
typedef struct {
  uint8_t *at, *end;
} span_t;

#define MAX_SKIPS 8
static span_t s_skip[MAX_SKIPS];
static int s_nskip;
/* Some of it did not fit: nothing can be trusted after a reboot. */
static bool s_incomplete MDFW_KEEP;
bool mdfw_runtime_ram_incomplete(void) { return s_incomplete; }

static void skip(uint8_t *at, uint8_t *end) {
  if (!at || end <= at) return;
  if (s_nskip == MAX_SKIPS) s_incomplete = true;
  else s_skip[s_nskip++] = (span_t){at, end};
}

/* Adds [at, end) less whatever overlaps it in s_skip. */
static void add(uint8_t *at, uint8_t *end) {
  if (end <= at) return;
  for (int i = 0; i < s_nskip; i++) {
    if (s_skip[i].end <= at || s_skip[i].at >= end) continue;
    add(at, s_skip[i].at);
    add(s_skip[i].end, end);
    return;
  }
  if (s_count == MAX_RANGES) {
    s_incomplete = true;
    return;
  }
  s_ranges[s_count++] = (range_t){at, (size_t)(end - at), NULL};
}

#ifdef __APPLE__

/* __uninitialized_ram (pico.h). */
static span_t uninitialized(void) {
  Dl_info info;
  unsigned long len = 0;
  if (!dladdr((const void *)&mdfw_runtime_ram_power_on, &info)) return (span_t){NULL, NULL};
  uint8_t *at = getsectiondata(info.dli_fbase, "__DATA", "__mdfw_uninit", &len);
  return (span_t){at, at + len};
}

/* The .mdfw's __data, __bss and __common, but not its thread-locals
 * (__thread_*), which belong to each thread rather than to the image, nor
 * __mdfw_keep and __mdfw_uninit, sections of their own. */
static void find_ranges(void) {
  Dl_info info;
  if (!dladdr((const void *)&mdfw_runtime_ram_power_on, &info)) return;
  const struct mach_header_64 *mh = info.dli_fbase;
  if (mh->filetype == MH_EXECUTE) return;
  static const char *const segs[] = {"__DATA", "__DATA_DIRTY"};
  static const char *const sects[] = {"__data", "__bss", "__common"};
  for (size_t g = 0; g < 2; g++) {
    for (size_t s = 0; s < 3; s++) {
      unsigned long len;
      uint8_t *at = getsectiondata(mh, segs[g], sects[s], &len);
      if (at) add(at, at + len);
    }
  }
}

#else

extern char __start_mdfw_keep[] __attribute__((weak, visibility("hidden")));
extern char __stop_mdfw_keep[] __attribute__((weak, visibility("hidden")));
extern char __start_mdfw_uninit[] __attribute__((weak, visibility("hidden")));
extern char __stop_mdfw_uninit[] __attribute__((weak, visibility("hidden")));

/* __uninitialized_ram (pico.h). */
static span_t uninitialized(void) {
  return (span_t){(uint8_t *)__start_mdfw_uninit, (uint8_t *)__stop_mdfw_uninit};
}

typedef struct {
  uintptr_t self;
  bool found, exe;
  struct dl_phdr_info info;
} find_t;

static int find_image(struct dl_phdr_info *info, size_t size, void *arg) {
  (void)size;
  find_t *f = arg;
  for (int i = 0; i < info->dlpi_phnum; i++) {
    const ElfW(Phdr) *p = &info->dlpi_phdr[i];
    const uintptr_t at = info->dlpi_addr + p->p_vaddr;
    if (p->p_type == PT_LOAD && f->self >= at && f->self < at + p->p_memsz) {
      f->found = true;
      f->exe = !info->dlpi_name || !info->dlpi_name[0]; /* the program itself */
      f->info = *info;
      return 1;
    }
  }
  return 0;
}

/* The .mdfw's writable segments, less RELRO: the GOT and the like, which
 * the loader has made read-only by now. */
static void find_ranges(void) {
  find_t f = {.self = (uintptr_t)&s_saved};
  dl_iterate_phdr(find_image, &f);
  if (!f.found || f.exe) return;
  skip((uint8_t *)__start_mdfw_keep, (uint8_t *)__stop_mdfw_keep);
  skip((uint8_t *)__start_mdfw_uninit, (uint8_t *)__stop_mdfw_uninit);
  for (int i = 0; i < f.info.dlpi_phnum; i++) {
    const ElfW(Phdr) *p = &f.info.dlpi_phdr[i];
    if (p->p_type == PT_GNU_RELRO) {
      uint8_t *at = (uint8_t *)(f.info.dlpi_addr + p->p_vaddr);
      skip(at, at + p->p_memsz);
    }
  }
  for (int i = 0; i < f.info.dlpi_phnum; i++) {
    const ElfW(Phdr) *p = &f.info.dlpi_phdr[i];
    if (p->p_type == PT_LOAD && (p->p_flags & PF_W)) {
      uint8_t *at = (uint8_t *)(f.info.dlpi_addr + p->p_vaddr);
      add(at, at + p->p_memsz);
    }
  }
}

#endif

void mdfw_runtime_ram_noise(uint32_t seed) {
  const span_t s = uninitialized();
  uint32_t x = seed * 2654435769u | 1u; /* xorshift */
  for (uint8_t *at = s.at; at < s.end; at++) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *at = (uint8_t)(x >> 24);
  }
}

void mdfw_runtime_ram_power_on(void) {
  if (s_saved) {
    for (int i = 0; i < s_count; i++) {
      memcpy(s_ranges[i].at, s_ranges[i].saved, s_ranges[i].len);
    }
    return;
  }
  /* Before the emulator's log is set up: anything said here goes to
   * stderr. */
  s_saved = true;
  skip(mdfw_flash, mdfw_flash + MDFW_FLASH_BYTES);
  find_ranges();
  for (int i = 0; i < s_count; i++) {
    s_ranges[i].saved = malloc(s_ranges[i].len);
    if (!s_ranges[i].saved) {
      s_incomplete = true;
      s_count = i;
      break;
    }
    memcpy(s_ranges[i].saved, s_ranges[i].at, s_ranges[i].len);
  }
}
