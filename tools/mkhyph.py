#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Hyphenation data for ink: mkhyph.py <tex-hyphen package> <out-dir> <ro-dir>

Reads hyph-utf8's patterns from the package. Writes hyph-<lang>.txt, one Liang pattern a line, with each
exception turned into a pattern that wins, and LICENSES-hyph.txt with every file's own header.

nn uses the nb file, which is the same one.

Romanian doesn't come from hyph-utf8, whose file says its licence is "[None]". ro-dir holds LibreOffice's
ro/hyph_ro_RO.dic and ro/README_EN.txt (GPL 2.0 / LGPL 2.1 / MPL 1.1). Those patterns use the comma letters,
and older books the cedilla ones, so both go in.
"""
import os, re, sys
LANGS = "af be bg ca cs cy da de-1996 el-monoton en-gb en-us eo es et eu fi fr ga gl hr hu hy is it ka la lt lv mk nb nl oc pl pt rm ru sh-latn sk sl sq sr-cyrl sv tr uk".split()
pkg, out = sys.argv[1], sys.argv[2]
raw = f"{pkg}/hyph-utf8/tex/generic/hyph-utf8/patterns"
lic = ["Hyphenation patterns from hyph-utf8 (https://github.com/hyphenation/tex-hyphen). Each file's licence and credits, as its authors wrote them.\n"]
for l in LANGS:
    pats = open(f"{raw}/txt/hyph-{l}.pat.txt", encoding="utf-8").read().split()
    for p in pats:
        if "%" in p: sys.exit(f"{l}: odd pattern {p!r}")
    if os.path.exists(f"{raw}/txt/hyph-{l}.hyp.txt"):
        for w in open(f"{raw}/txt/hyph-{l}.hyp.txt", encoding="utf-8").read().split():
            parts = w.lower().split('-')
            word = ''.join(parts)
            cuts, n = set(), 0
            for part in parts[:-1]:
                n += len(part); cuts.add(n)
            pats.append('.' + ''.join((('9' if i in cuts else '8') if i else '') + c for i, c in enumerate(word)) + '.')
    with open(f"{out}/hyph-{l}.txt", "w", encoding="utf-8") as f:
        f.write('\n'.join(pats) + '\n')
    head = []
    for line in open(f"{raw}/tex/hyph-{l}.tex", encoding="utf-8", errors="replace"):
        if not line.startswith('%'): break
        head.append(line[1:].rstrip())
    lic.append(f"\n======== hyph-{l}.txt ========\n" + '\n'.join(head) + '\n')
if len(sys.argv) > 3:
    ro = sys.argv[3]
    pats = []
    for line in open(f"{ro}/hyph_ro_RO.dic", encoding="utf-8").read().split('\n')[1:]:
        p = line.strip()
        if not p or p.startswith('%'): continue
        if '/' in p or ' ' in p or not re.search(r'\d', p): sys.exit(f"ro: odd pattern {p!r}")
        pats.append(p)
    pats += [p.replace('ș', 'ş').replace('ț', 'ţ') for p in pats if 'ș' in p or 'ț' in p]
    with open(f"{out}/hyph-ro.txt", "w", encoding="utf-8") as f:
        f.write('\n'.join(pats) + '\n')
    lic.append("\n======== hyph-ro.txt ========\nFrom LibreOffice dictionaries, ro/hyph_ro_RO.dic\n\n" + open(f"{ro}/README_EN.txt", encoding="utf-8", errors="replace").read() + '\n')
open(f"{out}/LICENSES-hyph.txt", "w", encoding="utf-8").write(''.join(lic))
