#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Build the fixed-page worker separately. Keep the HTML engine, JavaScript and OCR out. It is copied to
# the small /tmp at every start, so it carries no Chinese, Japanese or Korean fallback font, 3.5 MB:
# PDFs almost always embed their own.
set -eu
zig=$1
platform=$2
out=$3
cc=clang
ar=ar
if [ "$platform" = arm ]; then
    cc="$zig cc -target arm-linux-musleabihf"
    ar="$zig ar"
fi
flags="-DFZ_ENABLE_HYPHEN=0 -DFZ_ENABLE_JS=0 -DFZ_ENABLE_HTML_ENGINE=0 -DFZ_ENABLE_HTML=0 -DFZ_ENABLE_EPUB=0 -DFZ_ENABLE_FB2=0 -DFZ_ENABLE_MD=0 -DFZ_ENABLE_MOBI=0 -DFZ_ENABLE_OFFICE=0 -DFZ_ENABLE_TXT=0 -DFZ_ENABLE_BROTLI=0 -ffunction-sections -fdata-sections -Os"
d=gen/mupdf/build/$platform
make -s -C gen/mupdf -j4 OUT="build/$platform" build=release CC="$cc" CXX="$cc" AR="$ar" \
    HAVE_OBJCOPY=no HAVE_LIBCRYPTO=no HAVE_LIBDL=no OS=ink \
    tofu=yes tofu_cjk=yes html=no mujs=no xps=no svg=no extract=no brotli=no \
    XCFLAGS="$flags" libs
$cc $flags -Wall -Wextra -Werror -Igen/mupdf/include src/pages.c "$d/libmupdf.a" "$d/libmupdf-third.a" -lm -o "$out"
