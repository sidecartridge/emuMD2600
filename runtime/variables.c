/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * File: variables.c
 * Description: The list of the firmware's variables when mdfw made none. In
 *              a file of its own: where the compiler sees that it has one
 *              element, it reads no further in the list that replaces it.
 */
#include <stddef.h>

#include "mdfw.h"

__attribute__((weak)) const emumd2600_variable_t *const mdfw_variable_tables[] = {NULL};
