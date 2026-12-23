/* Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* mdfw_app.c - the stand-in as a .mdfw: its own main() runs. */
#include "mdfw.h"

extern int main(void);
static void run(void) { main(); }

const mdfw_app_t mdfw_app = {.name = MDFW_NAME, .version = MDFW_VERSION, .main = run};
