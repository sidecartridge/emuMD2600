/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: stdio.c
 * Description: The debug UART: what the firmware prints goes to the log, in
 *              its place among the runtime's own lines. Only in a .mdfw,
 *              which mdfw builds with its name: a test's program prints to
 *              its terminal.
 */
#ifdef MDFW_NAME
#include <stdarg.h>
#include <stdio.h>

#include "runtime.h"

int vprintf(const char *fmt, va_list ap) {
  char buf[2048];
  const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  mdfw_runtime_print(buf);
  return n;
}
int printf(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  const int n = vprintf(fmt, ap);
  va_end(ap);
  return n;
}
/* What a compiler may make of a printf(). */
int puts(const char *text) {
  mdfw_runtime_print(text);
  mdfw_runtime_print("\n");
  return 0;
}
int putchar(int c) {
  const char text[2] = {(char)c, 0};
  mdfw_runtime_print(text);
  return c;
}
#endif
