<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# ink

ink is an e-reader interface in C for one device, the Kobo Clara Colour. It runs as root, as the device's only
interface, and a mistake in boot or install code can brick it. The full rules are in `AGENTS.md`.

- Everything from outside is hostile: EPUB, PDF and CBZ files, OPDS feeds, network and AI responses, and files on USB
  storage. A parser bug is a root bug. Check bounds and sizes before every copy, allocation and index, and size
  arithmetic for overflow.
- A path from a book must stay inside that book's directory: refuse `..` and absolute paths, including inside archives.
  Never build shell commands or paths from outside data by concatenation.
- Never log API keys, Wi-Fi passwords, OPDS URLs or keyboard tap positions. AI features must ask before sending book text.
- Touch: report a press at `SYN_REPORT`, never at `MT_TRACKING_ID`, and never drop events already read from the fd.
- `src/ui.c`, `src/touch.c` and `src/opds.c` do no I/O. Interface text goes through `L()` or `N_()`.
- Scripts in `tools/` that run on the device must back out and leave stock boot untouched when something is unexpected,
  and never `reboot -f`.
