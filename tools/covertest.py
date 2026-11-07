#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Cover-finding cases, one per way real EPUBs declare a cover. Needs zig build uitest.
   python3 -I tools/covertest.py"""
import os, struct, subprocess, sys, tempfile, zipfile, zlib

UITEST = ".zig-cache/host/uitest"

def png(w, h, tag):
    raw = b"".join(b"\0" + bytes([tag, 50, 50]) * w for _ in range(h))
    def ch(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + ch(b"IDAT", zlib.compress(raw)) + ch(b"IEND", b"")

COVER, DIAGRAM = png(300, 450, 200), png(300, 200, 10)
PAGE = lambda src: f'<html><body><img src="{src}"/></body></html>'
SVG = lambda src: f'<html><body><svg><image xlink:href="{src}"/></svg></body></html>'

def build(path, opf_body, files, opf="OEBPS/c.opf"):
    z = zipfile.ZipFile(path, "w")
    z.writestr("META-INF/container.xml", f'<container><rootfiles><rootfile full-path="{opf}"/></rootfiles></container>')
    z.writestr(opf, f"<package>{opf_body}</package>")
    d = os.path.dirname(opf)
    for n, b in files.items():
        z.writestr((d + "/" if d else "") + n, b)
    z.close()

DIA = '<item id="d" href="i/fig1.png" media-type="image/png"/>'
BASEF = {"i/fig1.png": DIAGRAM, "i/art.png": COVER}
CASES = [
 ("EPUB3 cover-image property", f'<manifest>{DIA}<item id="x" href="i/art.png" media-type="image/png" properties="cover-image"/></manifest>', BASEF, COVER, 0),
 ("meta, name before content", f'<metadata><meta name="cover" content="x"/></metadata><manifest>{DIA}<item id="x" href="i/art.png" media-type="image/png"/></manifest>', BASEF, COVER, 0),
 ("meta, content before name (4-Hour Workweek)", f'<metadata><meta content="x" name="cover"/></metadata><manifest>{DIA}<item id="x" href="i/art.png" media-type="image/png"/></manifest>', BASEF, COVER, 0),
 ("meta holds a file name, not an id (SICP)", f'<metadata><meta name="cover" content="art.png"/></metadata><manifest>{DIA}<item id="zz" href="i/art.png" media-type="image/png"/></manifest>', BASEF, COVER, 0),
 ("guide points at a page", f'<manifest>{DIA}<item id="zz" href="i/art.png" media-type="image/png"/></manifest><guide><reference type="cover" href="t/c.xhtml"/></guide>', {**BASEF, "t/c.xhtml": PAGE("../i/art.png")}, COVER, 0),
 ("guide points at a picture", f'<manifest>{DIA}</manifest><guide><reference href="i/art.png" type="cover"/></guide>', BASEF, COVER, 0),
 ("svg image in the cover page", f'<manifest>{DIA}</manifest><guide><reference type="cover" href="c.xhtml"/></guide>', {**BASEF, "c.xhtml": SVG("i/art.png")}, COVER, 0),
 ("only a cover.xhtml, not linear (One Hundred Years)", f'<manifest>{DIA}<item id="u" href="x/cover.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="q"/></spine>', {**BASEF, "x/cover.xhtml": PAGE("../i/art.png")}, COVER, 0),
 ("only a file called cover", f'<manifest>{DIA}<item id="u" href="i/Cover.png" media-type="image/png"/></manifest>', {"i/fig1.png": DIAGRAM, "i/Cover.png": COVER}, COVER, 0),
 ("'discover' is not a cover", f'<manifest>{DIA}<item id="u" href="i/discover.png" media-type="image/png"/></manifest>', {"i/fig1.png": DIAGRAM, "i/discover.png": DIAGRAM}, None, 1),
 ("declared wins over a named decoy", f'<metadata><meta content="x" name="cover"/></metadata><manifest><item id="u" href="i/cover-back.png" media-type="image/png"/><item id="x" href="i/art.png" media-type="image/png"/></manifest>', {"i/cover-back.png": DIAGRAM, "i/art.png": COVER}, COVER, 0),
 ("opf at the archive root", f'<metadata><meta content="x" name="cover"/></metadata><manifest><item id="x" href="OEBPS/i/art.png" media-type="image/png"/></manifest>', {"OEBPS/i/art.png": COVER}, COVER, 0, "c.opf"),
 ("nothing declared, image opens the book: a guess", f'<manifest>{DIA}<item id="a" href="a.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="a"/></spine>', {**BASEF, "a.xhtml": PAGE("i/art.png")}, COVER, 3),
 ("only diagrams deep in the book: none, not a diagram", f'<manifest>{DIA}<item id="a" href="a.xhtml" media-type="application/xhtml+xml"/><item id="b" href="b.xhtml" media-type="application/xhtml+xml"/><item id="c" href="c.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="a"/><itemref idref="b"/><itemref idref="c"/></spine>', {"i/fig1.png": DIAGRAM, "a.xhtml": "<html><body>Hi</body></html>", "b.xhtml": "<html><body>Hi</body></html>", "c.xhtml": PAGE("i/fig1.png")}, None, 1),
 ("declared cover that is missing: falls through", f'<metadata><meta name="cover" content="x"/></metadata><manifest>{DIA}<item id="x" href="i/gone.png" media-type="image/png"/></manifest>', BASEF, None, 1),
 ("path escape is refused", f'<metadata><meta name="cover" content="x"/></metadata><manifest><item id="x" href="../../../etc/passwd" media-type="image/png"/></manifest>', {}, None, 1),
]
fails = 0
with tempfile.TemporaryDirectory() as t:
    for c in CASES:
        name, body, files, want, rc = c[:5]
        opf = c[5] if len(c) > 5 else "OEBPS/c.opf"
        ep, out, wk = f"{t}/b.epub", f"{t}/out.img", f"{t}/work"
        if os.path.exists(out): os.remove(out)
        build(ep, body, files, opf)
        got = subprocess.run([UITEST, "cover", ep, out, wk], capture_output=True).returncode
        data = open(out, "rb").read() if os.path.exists(out) else None
        ok = got == rc and (want is None and data is None or data == want)
        print("ok  " if ok else "FAIL", name, "" if ok else f"rc={got} want={rc} got={'cover' if data==COVER else 'diagram' if data==DIAGRAM else data is not None}")
        fails += not ok
# A symbolic link followed by a file "inside" it must write nothing outside the work directory.
with tempfile.TemporaryDirectory() as t:
    victim = t + "/victim"; os.mkdir(victim)
    z = zipfile.ZipFile(t + "/b.epub", "w")
    z.writestr("META-INF/container.xml", '<container><rootfiles><rootfile full-path="c.opf"/></rootfiles></container>')
    z.writestr("c.opf", '<package><manifest><item id="a" href="x" media-type="image/png" properties="cover-image"/>'
                        '<item id="b" href="x/rcS" media-type="image/png" properties="cover-image"/></manifest></package>')
    link = zipfile.ZipInfo("x"); link.create_system = 3; link.external_attr = 0o120777 << 16
    z.writestr(link, victim)
    z.writestr("x/rcS", COVER)
    z.close()
    got = subprocess.run([UITEST, "cover", t + "/b.epub", t + "/out.img", t + "/work"], capture_output=True).returncode
    ok = got == 1 and not os.path.exists(victim + "/rcS") and not os.path.exists(t + "/out.img")
    print("ok  " if ok else "FAIL", "symbolic link in an archive is refused")
    fails += not ok
print(f"{len(CASES)} cases, {fails} failed")
sys.exit(1 if fails else 0)
