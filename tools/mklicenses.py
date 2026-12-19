#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generates licenses_data.h, on stdout: what About > Licences shows. Arguments are name=path, from tools/setup.py.

Each text comes from the package it describes, or from gen/.
Lines a licence wrapped by hand are joined, so they rewrap on the screen. Lines it kept short stay as they are.
"""
import re, sys
P = dict(a.split('=', 1) for a in sys.argv[1:])
def rd(p):
    return open(p, encoding='utf-8', errors='replace').read()
def freeserif():
    from fontTools.ttLib import TTFont
    n = TTFont('gen/fonts/FreeSerif.ttf')['name']
    get = lambda i: next(str(r) for r in n.names if r.nameID == i and r.platformID == 3)
    return get(0) + "\n\n" + (get(13) if any(r.nameID == 13 for r in n.names) else "GNU FreeFont: GNU General Public License, version 3 or later, with the GNU font exception.")
def cmap_notice():
    # MuPDF compiles Adobe's CMaps into the worker. Their BSD notice travels in each file's header.
    lines = rd("gen/mupdf/resources/cmaps/Adobe-GB1-UCS2").splitlines()
    return "\n".join(l[len("%%Copyright:"):].strip() for l in lines if l.startswith("%%Copyright:")).strip("- \n")
def stb():
    t = rd(P['stb'] + '/stb_truetype.h')
    return t[t.index('This software is available under 2 licenses'):].rsplit('*/', 1)[0].rstrip('-\n ')
OFL = "SIL Open Font License 1.1"
GPL = rd('gen/licenses/GPL-3.0.txt')
ITEMS = [
    ("ink", "GPL-3.0-or-later", "Copyright (C) 2026 the ink contributors.\n\nink is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.\n\nink is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.\n\n" + GPL),
    ("CA certificates", "MPL 2.0", "The root certificates ink trusts when it talks to AI providers: Mozilla's list, as packaged by the curl project (https://curl.se/docs/caextract.html).\n\n" + rd('gen/licenses/MPL-2.0.txt')),
    ("Font Awesome", "OFL 1.1, CC BY 4.0", rd(P['font_awesome'] + '/LICENSE.txt')),
    ("FreeSerif", "GPL 3, font exception", freeserif() + "\n\n" + GPL),
    ("HarfBuzz", "MIT", rd(P['harfbuzz'] + '/COPYING')),
    ("Hyphenation patterns", "Each language's own", rd('gen/fonts/script/LICENSES-hyph.txt')),
    ("Inter", OFL, rd('gen/fonts/Inter-LICENSE.txt')),
    ("Keyboard dictionaries", "MIT, Apache 2.0, BSD", rd('gen/fonts/script/LICENSES-ime.txt')),
    ("Literata", OFL, rd('gen/fonts/Literata-OFL.txt')),
    ("Mbed TLS", "Apache 2.0", "Secure connections. Mbed TLS is offered under Apache 2.0 or GPL 2.0 or later, and ink uses it under Apache 2.0.\n\n" + rd('gen/mbedtls/LICENSE')),
    ("MuPDF worker", "AGPL 3 and components", "ink-pages uses MuPDF 1.28.7 by Artifex Software.\n\n" +
     "Portions of this software are copyright \u00a9 2026 The FreeType Project (https://freetype.org). All rights reserved.\n" +
     "This software is based in part on the work of the Independent JPEG Group.\n\n" +
     "resources/cmaps (Adobe CMap resources)\n" + cmap_notice() + "\n" +
     "\n".join(p + "\n" + rd("gen/mupdf/" + p) for p in (
         "COPYING", "resources/fonts/urw/OFL.txt",
         "thirdparty/freetype/docs/FTL.TXT", "thirdparty/jbig2dec/LICENSE", "thirdparty/lcms2/LICENSE",
         "thirdparty/libjpeg/README", "thirdparty/openjpeg/LICENSE", "thirdparty/zlib/LICENSE"))),
    ("musl, Zig runtime", "MIT", "The Kobo executables are statically linked and contain the musl C library and a few low-level routines from Zig's compiler_rt.\n\nmusl\n\n" + rd(P['musl']) + "\n\nZig\n\n" + rd(P['zig_license'])),
    ("Noto fonts", OFL, rd('gen/fonts/script/OFL-noto.txt')),
    ("SheenBidi", "Apache 2.0", rd(P['sheenbidi'] + '/LICENSE')),
    ("WordNet", "Princeton WordNet 3.0", rd("gen/licenses/WordNet.txt")),
    ("stb", "MIT or public domain", "stb_image and stb_truetype by Sean Barrett.\n\n" + stb()),
]
def unwrap(t):
    t = re.sub(r'[\x00-\x09\x0b-\x1f\x7f]', ' ', t.replace('\r\n', '\n').replace('\f', '\n'))
    out, cur = [], ''
    for raw in t.split('\n'):
        l = raw.strip()
        if not l:
            if cur: out.append(cur); cur = ''
            continue
        starts_item = re.match(r'(\d+[.)]|[-*•]|\([a-z0-9]+\)|=+ )\s', l) or set(l) <= set('-=_ *') or l.lower().startswith('copyright')
        if cur and not starts_item and len(prev) >= 50:
            cur += ' ' + l
        else:
            if cur: out.append(cur)
            cur = l
        prev = l
    if cur: out.append(cur)
    return '\n'.join(out) + '\n'
def c(s):
    b = s.encode('utf-8')
    parts, line = [], ''
    for i in range(0, len(b)):
        ch = b[i]
        line += '\\"' if ch == 34 else '\\\\' if ch == 92 else '\\n' if ch == 10 else chr(ch) if 32 <= ch < 127 and ch != 63 else '\\%03o' % ch
        if len(line) > 110 or ch == 10: parts.append('"' + line + '"'); line = ''
    if line: parts.append('"' + line + '"')
    return '\n    '.join(parts) if parts else '""'
print("/* Generated by tools/mklicenses.py. */")
print("static const struct { const char *name, *kind, *text; } LICENSES[] = {")
for n, k, t in ITEMS:
    print(f"  {{ {c(n)}, {c(k)},\n    {c(unwrap(t))} }},")
print("};")
print("#define LICENSES_N ((int)(sizeof LICENSES / sizeof *LICENSES))")
