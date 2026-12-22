#!/usr/bin/env python3
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-3.0-or-later
"""header.py NAME=FILE.bin ...: the ROMs as C arrays, on standard output."""
import sys

print("/* Made by rom/Makefile from hello.asm. */")
for arg in sys.argv[1:]:
    name, path = arg.split("=")
    with open(path, "rb") as f:
        data = f.read()
    print("static const uint8_t %s[%d] = {" % (name, len(data)))
    for i in range(0, len(data), 24):
        print("    " + "".join("%d," % b for b in data[i:i + 24]))
    print("};")
