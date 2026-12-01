#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compila o núcleo para Linux PowerPC64 big-endian (mesma ordem de bytes do PS3) com o backend
# nulo e roda no qemu. Uso (no WSL): tools/ps3/test_be.sh [args do ptrun_null]
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/be
SRC="runtime/core/*.c runtime/builtins/*.c runtime/platform/null/main_null.c runtime/platform/audio_null.c runtime/platform/file_stdio.c"
if [ ! -f build/be/ptrun_null ] || [ -n "$(find runtime -name '*.[ch]' -newer build/be/ptrun_null | head -1)" ]; then
    tools/ps3/ppc64be.sh cc -O2 -std=gnu99 -Wall -Wno-unused-function -fno-strict-aliasing -DPT_NULL=1 \
        -o build/be/ptrun_null $SRC -lm -lpthread
fi
tools/ps3/ppc64be.sh run build/be/ptrun_null --save out/save_be "$@"
