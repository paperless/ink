<p align="center"><img src="docs/banner.jpg" alt="Coloured ink swirling through water" width="100%"></p>

<h1 align="center">ink</h1>

<p align="center">
  <strong>A reading interface for the Kobo Clara Colour, written from scratch in C.</strong><br>
  It replaces Kobo's software, starts straight into your library, and draws directly to the screen.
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

<sub>Every screenshot here is drawn on a computer by ink's own code (<code>zig build uitest</code>). Colours look softer
on the real e-ink screen. Book text from <a href="https://www.gutenberg.org">Project Gutenberg</a>, covers from
<a href="https://standardebooks.org">Standard Ebooks</a>, CC0.</sub>

> [!CAUTION]
> **Installing ink could brick your Kobo.** ink has only ever run on one Clara Colour, and the installer has never been
> run from start to finish on a stock device. Read [INSTALL.md](INSTALL.md) first, and only try it on a Kobo you can
> afford to lose.

ink is everything the Kobo shows: library, reader, settings and Wi-Fi, with its own text engine, fonts and keyboards.
There's no account or store. You bring DRM-free books over USB or from your own OPDS server, and ink sends nothing
anywhere unless you set up book sync or AI.

I built ink with AI coding agents, mainly Claude Code, and tested it on the real device.

## Features

The [reader guide](docs/reading.md) shows how to use each of these.

### Reading

<table>
  <tr>
    <td width="25%"><img src="docs/screens/word.png" alt="The word card: a definition of curious, with Highlight, Add note and Explain"></td>
    <td width="25%"><img src="docs/screens/goto.png" alt="Go to: a page slider, bookmark, time left in the chapter, and contents, search and AI"></td>
    <td width="25%"><img src="docs/screens/menu.png" alt="The top menu: Library, Light, Text, Go to and Settings"></td>
    <td width="25%"><img src="docs/screens/light.png" alt="Brightness and natural light, set to follow the time of day"></td>
  </tr>
</table>

- **Text your way:** six sizes, a choice of fonts or your own `.ttf` and `.otf` files, line spacing, margins, text
  weight, justification and hyphenation in 45 languages
- **Books as they were written:** chapter headings, bold, italics and pictures. Follow footnotes and internal links, and
  hold a picture to enlarge it and pan around
- **Find your place:** a page slider with a way back to where you jumped from, the contents, search, and bookmarks
- **Time left** in the chapter or book, estimated from your own reading pace
- **Page turns** by tapping or swiping. Swap the sides, or make both sides go forward. Right-to-left books turn the
  other way
- **Night mode**, which shows white text on black
- **Resume on startup**, to reopen your last book when the Kobo starts
- **Full refreshes** as often as you like, to clear ghosting

### Formats

| Format | How ink reads it |
|---|---|
| EPUB and KEPUB | Reflowed, with headings, emphasis, links and pictures. Includes `.kepub.epub` files from Calibre |
| Plain text | UTF-8 `.txt`, reflowed |
| Markdown | `.md` and `.markdown`, with simple headings, bullets, bold, italics and code |
| PDF | The original pages, including scans |
| CBZ | Comics and manga, one image per page |

PDF and CBZ pages fit the width, fit the page or show at double size, and pan when magnified. Each book can page left
to right or right to left, for manga. Books with DRM can't be opened.

### Words and notes

- **Select a word** by holding it, and drag to select more
- **Offline English dictionary**, from WordNet, with no Wi-Fi or key. Add your own words in a simple tab-separated
  file
- **Highlights and notes**, browsable across all your books, and kept as plain text files you can copy or edit on a
  computer
- **Reading stats:** time and pages today, this week and in total, days read, and books finished and in progress

### Library

<table>
  <tr>
    <td width="25%"><img src="docs/screens/library_list.png" alt="Three books in list view, with a favourite and reading status"></td>
    <td width="25%"><img src="docs/screens/details.png" alt="Book details: format, notes, favourite, status, collection, publisher and synopsis"></td>
    <td width="25%"><img src="docs/screens/library_options.png" alt="Library options: view, status filters, favourites, history and collections"></td>
    <td width="25%"><img src="docs/screens/collections.png" alt="Collections, with the number of books in each"></td>
  </tr>
</table>

- **Covers or a list**, sorted by recent, title, author or progress, with search by title or author
- **Favourites, collections and reading status**: unread, reading or finished, set by hand or from your progress
- **History** of the books you've opened, most recent first
- **Book details:** format, size, publisher, series, language and synopsis, the book's notes and bookmarks, and a way to
  delete it
- **Covers** found inside each book and prepared in the background, so browsing doesn't wait
- **Up to 20,000 books**, copied over USB from Settings, or synced hourly over Wi-Fi from an OPDS catalogue such as
  Calibre's

### Optional AI

Bring your own Claude or OpenAI key, choose the model, and use:

- **Translation as you read**, into any of 70 languages, laid out as ordinary pages
- **Catch me up:** a recap of the story so far, with no spoilers
- **Highlights digest:** a summary of what you've highlighted and noted
- **Explain and language help** for any word or passage you select
- **Fix my library:** correct garbled titles and authors, from the titles and file names alone

ink asks before sending text from a book, and each request is billed to your own account. Keys move off the Kobo's
storage into a file only the system can read. Only use these features on public-domain books or documents you have
the right to use this way.

### The device

<table>
  <tr>
    <td width="25%"><img src="docs/screens/settings.png" alt="Settings: Wi-Fi, book sync, light, text size, colourful mode, AI, USB storage and power"></td>
    <td width="25%"><img src="docs/screens/stats.png" alt="Reading stats for today, the last seven days and all time"></td>
    <td width="25%"><img src="docs/screens/ai.png" alt="AI for one book: catch me up, highlights digest and page translation"></td>
    <td width="25%"><img src="docs/screens/wifi.png" alt="Wi-Fi networks, with signal strength and saved networks"></td>
  </tr>
</table>

- **Light:** brightness and warmth, with natural light that follows the time of day
- **Wi-Fi:** join, switch and forget networks
- **Sleep and power off:** sleep after a time you choose. The sleep screen shows the cover of the book you're reading,
  or a picture of your own
- **Battery:** a warning at 10%, and a safe shutdown before it runs out
- **Device readings:** battery charge, voltage, health and temperature, and a history of what woke the Kobo
- **Touch calibration**, time zones, storage and cache use, restart, power off and factory reset
- **Colourful mode**, a brighter theme for the colour screen
- **A rescue screen** if ink fails to start three times, which turns on USB so you can copy your files off

### Languages

<table>
  <tr>
    <td width="25%"><img src="docs/screens/languages.png" alt="The interface language list, in Portuguese, with Slovenian, Serbian, Turkish, Vietnamese, Bulgarian, Russian, Ukrainian and Hindi"></td>
    <td width="25%"><img src="docs/screens/settings_ja.png" alt="Settings in Japanese"></td>
    <td width="25%"><img src="docs/screens/goto_de.png" alt="Go to in German, over a page of Alice's Adventures in Wonderland"></td>
    <td width="25%"><img src="docs/screens/menu_zh.png" alt="The library menu in Chinese"></td>
  </tr>
</table>

- **Almost any script:** Latin, Cyrillic, Greek, Armenian, Georgian, Hebrew, Arabic, Persian, Urdu in Nastaliq,
  Chinese, Japanese, Korean and Indian scripts
- **Keyboards** for 27 languages and scripts, switched with a globe key
- **The interface** in 24 languages, set in Settings > General: English (UK and US), Spanish (Spain and Latin
  America), Catalan, German, French, Portuguese (Portugal and Brazil), Croatian, Serbian, Slovenian, Turkish, Vietnamese,
  Bulgarian, Russian, Ukrainian, Hindi, Bengali, Punjabi, Tamil, Chinese (Simplified), Japanese and Korean

## Limitations

- **Only the Clara Colour.** Other Kobos have different screens and boot scripts, and the installer refuses them.
- **No Kobo store, account sync or Overdrive.** Those belong to Kobo's software, which doesn't run alongside ink.
  Firmware updates stop too.
- **PDF and CBZ are shown as images.** Search, word selection and AI work in reflowable books.
- **Book sync downloads EPUBs only.** Copy other formats over USB.
- **The built-in dictionary is English.**
- **The translations haven't been checked by native speakers.** Each language is one file in `i18n/`.

## The Kobo it was built on

Everything here was developed and tested on one device:

- **Model:** Kobo Clara Colour, with a MediaTek MT8113T and a 1072 × 1448 Kaleido colour e-ink screen
- **Firmware before ink:** 4.46.23852
- **Kernel:** 4.9.77, the one that ships on the device, which ink keeps

Other Clara Colours may differ, especially on other firmware.

[What I learned about this device](docs/clara-colour.md) may help if you're hacking on one yourself: partitions, waveform
timings, the boot sequence, and the boot counter that asks for a factory reset.

## Install

There are no prebuilt downloads. Build ink (below), then follow [INSTALL.md](INSTALL.md). It takes a USB cable and a
few minutes, and the same guide covers updating and uninstalling.

## Build

You need [Zig](https://ziglang.org/download/) 0.17.1, Python 3, GNU Make and a shell. The host tests also use clang,
libc++, ar and unzip.

```sh
python3 -m venv .venv && . .venv/bin/activate
pip install -r tools/requirements.txt   # the font and image tools the build uses

zig build          # the Kobo binaries, in zig-out/bin
zig build test     # the host tests
zig build uitest   # the screen renderer that draws the screenshots
zig build package  # zig-out/KoboRoot.tgz, the installer
```

The first build downloads libraries, fonts and data, pinned by checksum, and generates what it needs into `gen/`. Allow
at least 3 GB of disk space for generated files and build caches.

To move a pin: `zig fetch --save=<name> <url>` for a package in `build.zig.zon`, or edit `tools/mkdeps.py` and run it for
a file in `tools/assets.txt`.

## How it works

- **Boot:** the installer patches the Kobo's boot script to start ink instead of Kobo's software, which stays on the
  device, unused. [INSTALL.md](INSTALL.md#what-the-installer-changes) lists every change.
- **Screen:** ink writes to the framebuffer and picks the e-ink waveform for each update, with a colour waveform only
  where there's colour.
- **Text:** ink lays out and hyphenates text itself, with HarfBuzz for shaping and SheenBidi for right-to-left text.
  Interface fonts and icons are baked into the program as bitmaps.
- **Untrusted files:** books, feeds and network replies are treated as hostile. EPUBs are unpacked with checked paths
  and sizes, and PDF and CBZ pages are drawn by MuPDF in a separate process without root.

| Path | What |
|---|---|
| `src/app.c` | The app: screens, input, state |
| `src/ui.c` | Drawing each screen |
| `src/ink.c` | Text engine: layout, pages, glyphs |
| `src/script.c` | Scripts: font choice, shaping, direction |
| `src/hyph.c` | Hyphenation |
| `src/epub.c`, `src/opds.c` | Reading books, and fetching them |
| `src/document.c`, `src/pages.c` | File formats, dictionary and fixed-page rendering |
| `src/ai.c` | Claude and OpenAI |
| `src/hosttest.c` | Tests that run on your computer |
| `tools/` | The build, generators, the installer and scripts that run on the device |
| `docs/` | Notes on the device, the reader guide and the screenshots |

[AGENTS.md](AGENTS.md) has the rules the code follows and how to test on a device, if you want to change it for
your own Kobo.

## Security

ink runs as root, so please report vulnerabilities privately, as described in [SECURITY.md](SECURITY.md).

## Licence

Copyright © 2026 João Josézinho.

The reader uses the [GNU General Public License, version 3 or later](LICENSE). The separate `ink-pages` helper
uses MuPDF and is licensed under the [GNU Affero General Public License, version 3 or later](LICENSE-AGPL). See
[THIRD_PARTY.md](THIRD_PARTY.md) or Settings > General > About > Licences for the bundled licences.

If you share a build, share the source with it, including the pinned libraries. Both licences require that.

ink isn't affiliated with Rakuten Kobo. Kobo is a trademark of its owner.
