#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# host.sh test|uitest <harfbuzz> <sheenbidi> <stb>: the programs that run on this machine. Run through zig build.
# The system's compiler, for AddressSanitizer. It uses libc++ only here: none of this ships.
set -e
WHAT=$1; HB=$2; SB=$3; STB=$4
O=.zig-cache/host; mkdir -p "$O"
INC="-Isrc -Igen/include -isystem $STB -isystem $HB/src -isystem $SB/Headers -Igen/mbedtls/include -Igen/mbedtls/library"
# The warnings in build.zig, without -Werror: this is whatever clang the machine has, and a newer one warns about more.
W="-Wall -Wextra -Wshadow -Wformat=2 -Wmissing-prototypes -Wimplicit-fallthrough -Wno-unused-parameter -Wno-unused-result -Wno-misleading-indentation"
# Any sanitizer report stops the tests: by default UBSan prints one and carries on, and the run still passes.
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -g"
HBF="-DHB_NO_MT -DHB_NO_ATEXIT -DHB_NO_GETENV -DHB_NO_MMAP -DHB_NO_OPEN -DHAVE_ROUND -fno-exceptions -fno-rtti -fno-threadsafe-statics -fvisibility=hidden -g0"
[ -f "$O/hb.o" ] || clang++ -std=c++17 -O1 $HBF -c "$HB/src/harfbuzz.cc" -o "$O/hb.o"
[ -f "$O/sb.o" ] || clang -O1 -I"$SB/Headers" -I"$SB/Source" -DSB_CONFIG_UNITY -c "$SB/Source/SheenBidi.c" -o "$O/sb.o"
if [ ! -f "$O/libmbed.a" ]; then
    rm -rf "$O/mbed"; mkdir -p "$O/mbed"
    ls gen/mbedtls/library/*.c | O="$O" xargs -P "$(getconf _NPROCESSORS_ONLN)" -I{} sh -c \
        'clang -O1 -Igen/mbedtls/include -Igen/mbedtls/library -c "$1" -o "$O/mbed/$(basename "$1").o"' sh {}
    ar rcs "$O/libmbed.a" "$O"/mbed/*.o
fi
if [ "$WHAT" = test ]; then
    clang $W $SAN $INC -c src/script.c -o "$O/script.o"
    clang $W $SAN $INC \
        src/hosttest.c src/document.c src/hyph.c src/kb.c src/touch.c src/ui.c src/ink.c src/opds.c src/epub.c src/image.c src/notes.c src/ai.c src/net.c "$O/libmbed.a" \
        "$O/script.o" "$O/hb.o" "$O/sb.o" -lm -lc++ -o "$O/hosttest"
    sh tools/pages.sh zig host gen/host-pages
    python3 -I tests/formats.py
else
    clang $W $INC -O1 -c src/script.c -o "$O/script-o1.o"
    clang $W $INC -O1 src/uitest.c src/hyph.c src/kb.c src/ui.c src/ink.c src/epub.c src/opds.c src/image.c \
        "$O/script-o1.o" "$O/hb.o" "$O/sb.o" -lm -lc++ -o "$O/uitest"
    echo "$O/uitest: run with INK_SCRIPT_FONTS=gen/fonts/script"
fi
