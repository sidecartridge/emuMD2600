/* Copyright (C) 2026 Neil Rackett
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* mdfw_app.c - the Wi-Fi example as a .mdfw: its own main() runs. -O url= is
 * the page it fetches; with -O wifi_forward=tcp:8080:80 its own one is at
 * http://localhost:8080. */
#include <stdio.h>

#include "mdfw.h"

extern int main(void);
extern const char *demo_url;

static void run(void) {
  static char url[256];
  if (mdfw_option("url")) {
    snprintf(url, sizeof(url), "%s", mdfw_option("url"));
    demo_url = url;
  }
  main();
}

const mdfw_app_t mdfw_app = {.name = MDFW_NAME, .version = MDFW_VERSION, .main = run};
