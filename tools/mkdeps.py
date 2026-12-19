#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes tools/assets.txt: files that can't come as Zig packages, because each lives in a repository of many
gigabytes. Run it to move a pin; it downloads each URL and records its checksum. tools/setup.py checks them."""
import hashlib, urllib.request
NOTO = "86ce02c0fe7890f5936c5dffb26fca0797d1be64"
CJK = "9b0f1436e455d902de067a2501422e5dc71ad16b"
GF = "4e5f06dbb274a27ebe71ed54ea706b3ee40eabd9"
MOZC = "975d7d6b344500c3d83b3ac4873cad0ced6b26f1"
ICONS = "7a6199a2ac7d20b529f863b6aceb20d2c6529207"
LO = "80bedbd4f97f262e99f35e7b9a9413626f189a63"
GH = "https://raw.githubusercontent.com"
files = []
for f in "NotoSerif NotoSerifDevanagari NotoSerifBengali NotoSerifTamil NotoSerifTelugu NotoSerifGujarati NotoSerifGurmukhi NotoSerifKannada NotoSerifMalayalam NotoSerifOriya NotoNaskhArabic NotoNastaliqUrdu NotoSerifHebrew NotoSerifArmenian NotoSerifGeorgian".split():
    files.append((f"{GH}/notofonts/notofonts.github.io/{NOTO}/fonts/{f}/hinted/ttf/{f}-Regular.ttf", f"fonts/script/{f}-Regular.ttf"))
files += [
    (f"{GH}/notofonts/noto-cjk/{CJK}/Serif/OTC/NotoSerifCJK-Regular.ttc", "fonts/script/NotoSerifCJK-Regular.ttc"),
    (f"{GH}/notofonts/noto-cjk/{CJK}/Serif/LICENSE", "fonts/script/OFL-noto.txt"),
    (f"{GH}/google/fonts/{GF}/ofl/literata/Literata%5Bopsz,wght%5D.ttf", "fonts/Literata-VF.ttf"),
    (f"{GH}/google/fonts/{GF}/ofl/literata/OFL.txt", "fonts/Literata-OFL.txt"),
    (f"{GH}/LibreOffice/dictionaries/{LO}/ro/hyph_ro_RO.dic", "src/ro/hyph_ro_RO.dic"),
    (f"{GH}/LibreOffice/dictionaries/{LO}/ro/README_EN.txt", "src/ro/README_EN.txt"),
    (f"{GH}/simple-icons/simple-icons/{ICONS}/icons/claude.svg", "src/logos/claude.svg"),
    (f"{GH}/simple-icons/simple-icons/{ICONS}/icons/openai.svg", "src/logos/openai.svg"),
    ("https://curl.se/ca/cacert-2026-10-20.pem", "ca-bundle.pem"),
    # a Zig package can't be bz2, and the plain source archive lacks generated files
    ("https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.7/mbedtls-3.6.7.tar.bz2", "src/mbedtls.tar.bz2"),
    ("https://github.com/ArtifexSoftware/mupdf-downloads/releases/download/1.28.7/mupdf-1.28.7-source.tar.gz", "src/mupdf.tar.gz"),
    ("https://wordnetcode.princeton.edu/3.0/WordNet-3.0.tar.gz", "src/wordnet.tar.gz"),
    ("https://www.gnu.org/licenses/gpl-3.0.txt", "licenses/GPL-3.0.txt"),
    ("https://www.mozilla.org/media/MPL/2.0/index.f75d2927d3c1.txt", "licenses/MPL-2.0.txt"),
]
files += [(f"{GH}/google/mozc/{MOZC}/src/data/dictionary_oss/dictionary0{i}.txt", f"src/ime/dictionary0{i}.txt") for i in range(10)]
with open("tools/assets.txt", "w") as o:
    for url, dest in files:
        b = urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "ink-build"}), timeout=300).read()
        o.write(f"{hashlib.sha256(b).hexdigest()} {dest} {url}\n")
        print(dest, len(b), flush=True)
