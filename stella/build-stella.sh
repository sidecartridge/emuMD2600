#!/bin/bash
# Build Stella with Atari 2600 Multi-device support.
# Copyright (C) 2026 Neil Rackett
# Copyright (C) 2026 GOODDATA LABS SL
# SPDX-License-Identifier: GPL-2.0-or-later
#
#   build-stella.sh [stella source folder]
#
# The fork of Stella (its release 7.0 with our changes, on the emumd2600
# branch) is fetched at the commit below into a per-user cache
# ($EMUMD2600_CACHE, else ~/.cache/emumd2600), kept out of emuMD2600 itself
# (often a submodule). Each commit gets a folder of its own,
# stella-forks/<commit>, so projects that pin different emuMD2600s keep
# their own Stella and never rebuild each other's; later runs just rebuild.
# STELLA_GIT fetches from somewhere else (a local clone, say), and JOBS
# limits the parallel compiles. Prints the path of the stella binary last.
#
# From EmuMD's hatari/build-hatari.sh (github.com/neilrackett/emumd at
# b2d60ff).
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
CACHE=${EMUMD2600_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/emumd2600}
STELLA_GIT=${STELLA_GIT:-https://github.com/sidecartridge/stella.git}
# The fork's emumd2600 branch, as this version of emuMD2600 was made for.
STELLA_COMMIT=${STELLA_COMMIT:-88e5f547ef857fd15126667875777f1cdafe2b4f}
# Where mdfw looks for it too (STELLA_SRC in tools/mdfw).
SRC=${1:-$CACHE/stella-forks/${STELLA_COMMIT:0:12}}
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}

sha1() { if command -v shasum >/dev/null; then shasum -a 1; else sha1sum; fi | cut -d' ' -f1; }

# What it needs, before anything is downloaded.
missing=()
for tool in git make c++ pkg-config sdl2-config; do
    command -v "$tool" >/dev/null || missing+=("$tool")
done
pkg-config --exists libpng 2>/dev/null || missing+=(libpng)  # for the pictures
if [ ${#missing[@]} -gt 0 ]; then
    echo "build-stella.sh: not found: ${missing[*]}. Install:" >&2
    echo "  macOS:  xcode-select --install; brew install sdl2 libpng pkg-config" >&2
    echo "  Linux:  sudo apt install git make g++ pkg-config libsdl2-dev libpng-dev" >&2
    exit 1
fi

# Stella's sources, at that commit.
if [ ! -d "$SRC/.git" ]; then
    mkdir -p "$SRC"
    git -C "$SRC" init -q
fi
if [ "$(git -C "$SRC" rev-parse -q --verify 'HEAD^{commit}' || true)" != "$STELLA_COMMIT" ]; then
    git -C "$SRC" fetch -q --depth 1 "$STELLA_GIT" "$STELLA_COMMIT" >&2
    git -C "$SRC" checkout -q -f --detach FETCH_HEAD >&2
    git -C "$SRC" clean -fdq -- src >&2
fi

# Both sides include emumd2600_plugin.h: Stella's copy must be this one.
if ! cmp -s "$HERE/../include/emumd2600_plugin.h" "$SRC/src/emucore/emumd2600_plugin.h"; then
    echo "build-stella.sh: Stella's src/emucore/emumd2600_plugin.h differs from" \
         "emuMD2600's include/emumd2600_plugin.h; make them the same, in the fork too" >&2
    exit 1
fi

# Stella's configure and make build inside its own folder.
cd "$SRC"
# (its make refuses a configuration older than the configure script)
# -O2 is its default only while CXXFLAGS and CPPFLAGS are both empty. It does not
# ask pkg-config where png.h is (/opt/homebrew on Apple Silicon), and goes on
# without pictures if it does not find it
pictures() { grep -q -e -DIMAGE_SUPPORT config.mak; }
if [ ! config.mak -nt configure ] || ! pictures; then
    rm -rf out
    CXXFLAGS="-O2 $(pkg-config --cflags libpng) ${CXXFLAGS:-}" ./configure >&2
    pictures || { echo "build-stella.sh: Stella's configure cannot use libpng" >&2; exit 1; }
fi
# M6502.ins comes with the sources. A checkout may leave it a moment older than
# M6502.m4, and make would then want m4 for it
[ src/emucore/M6502.ins -nt src/emucore/M6502.m4 ] || touch src/emucore/M6502.ins
make -j"$JOBS" >&2

# What it was built from, for mdfw run to compare.
sha1 < "$HERE/build-stella.sh" > .emumd2600-stamp
echo "$SRC/stella"
