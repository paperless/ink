<p align="center"><img src="docs/banner.jpg" alt="Coloured ink swirling through water" width="100%"></p>

<h1 align="center">ink</h1>

<p align="center">
  <strong>A reading interface for the Kobo Clara Colour, written from scratch in C.</strong><br>
  It replaces Kobo's software, boots straight into your library, and draws directly to the screen.
</p>

<p align="center">
  <a href="https://github.com/paperless/ink/actions/workflows/ci.yml"><img src="https://github.com/paperless/ink/actions/workflows/ci.yml/badge.svg" alt="CI status"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/licence-GPL--3.0--or--later-blue" alt="Licence: GPL 3.0 or later"></a>
</p>

<table>
  <tr>
    <td width="25%"><img src="docs/screens/library.png" alt="The library: a grid of book covers with reading progress"></td>
    <td width="25%"><img src="docs/screens/reading.png" alt="A page of Alice's Adventures in Wonderland with two coloured highlights"></td>
    <td width="25%"><img src="docs/screens/help.png" alt="An AI explanation of the phrase Curiouser and curiouser"></td>
    <td width="25%"><img src="docs/screens/scripts.png" alt="Search results in Arabic, Hindi, Chinese and Russian"></td>
  </tr>
</table>

<sub>Drawn on a computer by ink's own code (<code>zig build uitest</code>). Colours look softer on the real e-ink screen. Covers
from <a href="https://standardebooks.org">Standard Ebooks</a>, CC0.</sub>

> [!CAUTION]
> **Installing ink could brick your Kobo.** ink has only ever run on one Clara Colour, and the installer has never been
> run from start to finish on a stock device. Read [INSTALL.md](INSTALL.md) first, and only try it on a Kobo you can
> afford to lose.

ink is a personal project, shared as "here's what I built". There are no releases or support: to use it, build it from
source.

I built ink with AI coding agents, mainly Claude Code, and tested it on the real device.

## The Kobo it was built on

Everything here was developed and tested on one device:

- **Model:** Kobo Clara Colour, with a MediaTek MT8113T and a 1072 × 1448 Kaleido colour e-ink screen
- **Firmware before ink:** 4.46.23852
- **Kernel:** 4.9.77, the one that ships on the device, which ink keeps

Other Clara Colours may differ, especially on other firmware.

[What I learned about this device](docs/clara-colour.md) may help if you're hacking on one yourself: partitions, waveform
timings, the boot sequence, and the boot counter that asks for a factory reset.

## What it does

**Reading**
- EPUB, with fonts of your own, text size, spacing, margins, text weight, justification and hyphenation in 45 languages
- Almost any script: Latin, Cyrillic, Greek, Armenian, Georgian, Hebrew, Arabic, Persian, Urdu in Nastaliq, Chinese,
  Japanese, Korean and Indian scripts. Right-to-left books turn pages the other way
- Highlights, notes and search inside a book
- Night mode, natural light, and reading stats

**Library**
- Covers, search and sorting, and books copied over USB or synced from an OPDS server
- Hold a cover to delete a book

**Optional AI, with your own Claude or OpenAI key**
- Translate a book as you read it, into any of 70 languages, as ordinary pages
- A recap of the story so far, with no spoilers, and a digest of your highlights
- Explanations and language help for a word you select

AI features send text from your book to the provider you chose, and ask you first. Nothing is sent without a key.
Only use them on public-domain books or documents you have the right to use this way.

**Keyboards** for 27 languages and scripts, chosen with a globe key.

## What it doesn't do

- **Only the Clara Colour.** Other Kobos have different screens and boot scripts, and the installer refuses them.
- **Only EPUB.** No PDF, Mobi or comics yet.
- **No Kobo store, sync or Overdrive.** Those belong to Kobo's software, which doesn't run alongside ink.
- **No DRM.** Books with DRM can't be opened.

## Install

Build it (below), then follow [INSTALL.md](INSTALL.md). It takes a USB cable and a few minutes.

## Build

You need [Zig](https://ziglang.org) 0.17.1 and Python 3. To run the tests, also clang.

```sh
python3 -m venv .venv && . .venv/bin/activate
pip install -r tools/requirements.txt   # the font and image tools the build uses

zig build          # the Kobo binaries, in zig-out/bin
zig build test     # the host tests
zig build package  # zig-out/KoboRoot.tgz, the installer
```

The first build downloads libraries, fonts and data, pinned by checksum, and generates what it needs into `gen/`. Allow
about 650 MB of disk. Nothing third-party is in this repository.

Builds are reproducible with the [official Zig download](https://ziglang.org/download/): the same source gave a
byte-identical binary and installer on macOS and Linux. A Zig from a package manager, such as Homebrew, can give a
different binary.

To move a pin: `zig fetch --save=<name> <url>` for a package in `build.zig.zon`, or edit `tools/mkdeps.py` and run it for
a file in `tools/assets.txt`.

## How it's organised

| Path | What |
|---|---|
| `src/app.c` | The app: screens, input, state |
| `src/ui.c` | Drawing each screen |
| `src/ink.c` | Text engine: layout, pages, glyphs |
| `src/script.c` | Scripts: font choice, shaping, direction |
| `src/hyph.c` | Hyphenation |
| `src/epub.c`, `src/opds.c` | Reading books, and fetching them |
| `src/ai.c` | Claude and OpenAI |
| `src/hosttest.c` | Tests that run on your computer |
| `tools/` | The build, generators, the installer and scripts that run on the device |
| `docs/` | Notes on the device, and the screenshots above |

## Contributing

ink is open source, but not open to contributions, so I don't accept pull requests. You're welcome to fork it and
make it your own under the licence below. [AGENTS.md](AGENTS.md) explains how to work on the code.

## Licence

Copyright © 2026 João Josézinho.

ink is free software, under the GNU General Public License, version 3 or later: see [LICENSE](LICENSE). Third-party work
keeps its own licences: see [THIRD_PARTY.md](THIRD_PARTY.md), or Settings > General > About > Licences on the device.

ink isn't affiliated with Rakuten Kobo. Kobo is a trademark of its owner.
