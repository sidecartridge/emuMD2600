/*
 * Copyright (C) 2026 GOODDATA LABS SL
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * settings.h - the global settings that Booster keeps at the end of the flash.
 */
#ifndef SETTINGS_H
#define SETTINGS_H

/* A setting's value, a text; NULL if it is not there. */
const char *settings_get(const char *key);

#endif
