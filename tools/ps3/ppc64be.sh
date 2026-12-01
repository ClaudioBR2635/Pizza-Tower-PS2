#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compilador cruzado Linux PowerPC64 big-endian + qemu-user, extraídos em _deps/ppc64 (sem instalar
# nada no sistema; ver docs/ps3.md). Serve para testar o núcleo em big-endian sem o console.
#   tools/ps3/ppc64be.sh cc  <args do gcc>
#   tools/ps3/ppc64be.sh run <programa> [args]
R="$(cd "$(dirname "$0")/../.." && pwd)/_deps/ppc64/root"
export LD_LIBRARY_PATH="$R/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
case "$1" in
cc)
    shift
    exec "$R/usr/bin/powerpc64-linux-gnu-gcc-13" \
        -B"$R/usr/lib/gcc-cross/powerpc64-linux-gnu/13/" -B"$R/usr/powerpc64-linux-gnu/bin/" \
        -B"$R/usr/powerpc64-linux-gnu/lib/" \
        -isystem "$R/usr/powerpc64-linux-gnu/include" \
        -L"$R/usr/powerpc64-linux-gnu/lib" -L"$R/usr/lib/gcc-cross/powerpc64-linux-gnu/13" \
        -static "$@" ;;
run)
    shift
    exec "$R/usr/bin/qemu-ppc64-static" "$@" ;;
esac
