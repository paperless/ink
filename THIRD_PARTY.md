# Third-party work

The code, fonts and data below aren't in the repository. `zig build` fetches them, pinned by checksum: packages through
`build.zig.zon`, and single files from repositories too large to fetch whole through `tools/assets.txt`.
The app shows every licence under Settings > General > About > Licences, from `tools/mklicenses.py`. Add new ones there.

## Compiled into the Kobo binary

| What | Licence | Used for |
|---|---|---|
| HarfBuzz 15.1.0 | MIT | Text shaping |
| SheenBidi 3.0.0 | Apache 2.0 | The Unicode bidirectional algorithm |
| stb_image, stb_truetype | MIT or public domain | Images, and drawing glyphs from fonts |
| Mbed TLS 3.6.7 | Apache 2.0 (offered as Apache 2.0 or GPL 2.0+) | Secure connections |
| musl | MIT | The C library, from the Zig toolchain |
| Zig compiler_rt | MIT | A few low-level routines, from the Zig toolchain |
| Literata, Inter glyph bitmaps | SIL OFL 1.1 | Reading and interface text, baked into atlases |
| Font Awesome Free 6.7.2 icons | SIL OFL 1.1 for the font, CC BY 4.0 for the icons | Icons, baked into an atlas. Attribution: Fonticons, Inc. |

No C++ runtime ships: `tools/check-binary.sh` checks that. The host test programs use libc++, and aren't distributed.

## Shipped beside it, as separate files

| What | Licence |
|---|---|
| Noto Serif families, Noto Naskh Arabic, Noto Nastaliq Urdu, Noto Serif CJK | SIL OFL 1.1 |
| Inter (Regular, and Medium for interface text the atlases lack), Literata-Text (Literata at wght 440, opsz 12) | SIL OFL 1.1 |
| FreeSerif (GNU FreeFont 20120503) | GPL 3 or later, with the GNU font exception |
| Hyphenation patterns (hyph-utf8) | Each language's own: MIT, BSD, LPPL, LGPL and others. Czech, Macedonian and Serbian Cyrillic are GPL |
| Romanian hyphenation (LibreOffice dictionaries) | GPL 2 / LGPL 2.1 / MPL 1.1. hyph-utf8's own file states "[None]", so it isn't used |
| Input data: jieba, phrase-pinyin-data, pinyin-data | MIT |
| Input data: OpenCC | Apache 2.0 |
| Input data: Mozc dictionary_oss | BSD-3-Clause, with IPAdic and Okinawa terms (`tools/LICENSES-ime.txt`) |
| CA certificates (Mozilla's list, from curl.se) | MPL 2.0 |

## PDF and CBZ worker

The separate `ink-pages` program uses MuPDF 1.28.7 (Artifex Software, GNU AGPL v3), so it is licensed under the AGPL,
in [LICENSE-AGPL](LICENSE-AGPL). Its source and build script are `src/pages.c` and `tools/pages.sh`. The build pins the full
MuPDF archive in `tools/assets.txt`, and leaves out its Chinese, Japanese and Korean fallback font.

What the worker contains from that archive:

| What | Licence |
|---|---|
| FreeType | FreeType License. Portions of this software are copyright © 2026 The FreeType Project (https://freetype.org). All rights reserved. |
| IJG JPEG | IJG License. This software is based in part on the work of the Independent JPEG Group. |
| jbig2dec | AGPL 3 |
| Little CMS, OpenJPEG, zlib | MIT, BSD 2-Clause, zlib |
| Adobe CMap resources | BSD 3-Clause, Adobe Systems Incorporated |
| URW base fonts | SIL OFL 1.1 |

## Dictionary

The English dictionary uses Princeton WordNet 3.0, under the WordNet licence. The build keeps the first sense of each
entry and stores its definition beside the program.

## Screenshots

The covers in `docs/screens` and the text behind them are public domain. The covers are from
[Standard Ebooks](https://standardebooks.org), who release theirs under CC0, and the text is from Project Gutenberg.

## Logos

The Claude and OpenAI marks identify which service a model comes from. The drawings are simple-icons' (CC0), but
the marks are their owners' trademarks, and no licence here covers them.
