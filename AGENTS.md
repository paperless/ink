# Working on ink

ink is a from-scratch e-reader UI in C for one device, the Kobo Clara Colour. It runs as root, as the device's only UI, and a
mistake in boot or install code can brick it. Read [README.md](README.md) for what it does, and
[docs/clara-colour.md](docs/clara-colour.md) for the hardware.

## Commands

Needs official Zig 0.17.1, Python 3 with `tools/requirements.txt`, and clang and unzip for the tests.

```sh
zig build                       # Kobo binaries, in zig-out/bin
zig build test                  # host tests. Run these before you finish
zig build uitest                # builds the screen renderer, and prints how to run it
python3 -I tools/covertest.py   # cover finding, after uitest. Needs unzip, as ink does on the device
zig build package               # zig-out/KoboRoot.tgz
sh tools/check-binary.sh        # no C++ runtime in the binary
shellcheck -S error tools/*.sh
```

CI runs all of these. Any warning in ink's own C stops `zig build`: fix it rather than silence it (the flags are `warnings`
in `build.zig`). The host tests run under AddressSanitizer and UBSan, and any report stops them. A function used in more than
one file is declared in that file's header, never copied into the files that call it. Third-party code is fetched and generated into `gen/`, never committed. Pins live in `build.zig.zon` and
`tools/assets.txt`. A new dependency also needs an entry in `THIRD_PARTY.md` and `tools/mklicenses.py`.

No scanner reads those pins. Check Mbed TLS, HarfBuzz, SheenBidi, stb and MuPDF for security releases now and then, and
refresh the CA bundle. The gitleaks and Trivy versions in `.github/workflows/security-scan.yml` are pinned by SHA-256 and
bumped by hand, to a release at least 7 days old. Never use Trivy 0.69.4, a malicious release.

The version lives in `build.zig.zon`. There are no releases.

## Layout rules

- `src/ui.c`, `src/touch.c`, `src/opds.c` are pure, with no I/O, so the host tests can reach them. Device I/O belongs in
  `src/app.c` or `src/input.c`.
- New behaviour gets a check in `src/hosttest.c` where the host can test it. A new screen gets a render in `src/uitest.c`.
- Match the code around you. There's no formatter. Comments say why, not what.
- User-facing text is short and plain, in British English. The baked interface fonts are CP1252, so UI strings use `\x` escapes for characters outside ASCII.
- Interface text goes through `L("...")`, or `N_("...")` in a static table and `ui_label()` where it's shown. Never book text,
  file contents or anything sent to a model. A new or changed text needs a line in every `i18n/<tag>.tsv`: `zig build test`
  fails until each language has it, and `zig build i18n -- check <tag>` lists what's missing. Buttons must fit
  in every language, which the host tests measure.
- Every source file starts with an SPDX licence line.

## Rules that must not break

**Touch and input**
- Report a press at `SYN_REPORT`, never at `MT_TRACKING_ID`. Positions arrive after the id in the same frame, so reporting early
  delivers the previous tap's position.
- Never drop events already read from the fd. A lost release leaves `down` stuck, and the next tap vanishes.
- Only slot 0 moves the coordinates.
- Nothing tappable above `UI_ZONE`. A tap in the top fifth of every screen toggles the menu. In a book, holding there
  selects text, as on the rest of the page.
- Never log keyboard tap positions. They are the password, and logs can reach USB storage.

**Screen**
- Waveforms are this driver's own numbers, in `src/eink.h`. Other Kobos differ.
- `present()` in `src/app.c` picks GCC16 for regions with colour and GC16 for the rest. Don't use DU for interface pixels.
  GLR16 was tried for page turns, and it left a visible flicker.
- Font and icon atlases are baked bitmaps: a new interface size means regenerating a face. Only `ico_ids.h` may be included from
  many files, as the atlas header duplicates about 35 KB per file.

**Device and storage**
- Never `reboot -f`, and never power off hard while storage is mounted read-write. Failed disk checks lead towards a factory
  reset. To restart over SSH: `kill -USR2 $(pidof ink-run)`, which stops workers and remounts read-only first. Plain `reboot`
  does nothing while ink runs under rcS.
- ink must not hold `/mnt/onboard` open, because USB export unmounts it. It runs from `/tmp`, helpers from `/tmp/ink-bin`, with
  `cwd` at `/`.
- `/tmp` is a small tmpfs and has filled up before, which silently broke EPUB extraction. Scripts must clean up after themselves.
- Keep the boot-counter skip in `tools/boot-patch.sh`. Without it, every sixth boot asks for a factory reset.
- An install from USB never opens SSH. SSH is only for devices set up with `tools/recovery-update.sh`.
- The installer must back out and leave stock boot untouched when it doesn't recognise what it finds.

## Testing on a device

Only with a device you can afford to lose, set up for SSH. The account runs commands from stdin and ignores arguments, so pipe
them in, and don't pass `-t` to ssh.

```sh
INK_TEST=1 sh tools/deploy.sh <ip>     # run from /tmp, reading touch events from /tmp/tfifo
sh tools/deploy.sh <ip> --install      # install to the device
```

The scripts remember the device's SSH host key. If a reset changes it, they refuse to connect until you run `ssh-keygen -R <ip>`.

Then, on the device, run `recovery-update.sh` from `.kobo-ng/bin`, or a factory reset brings back the old build. Don't run it on
a device you plan to give away: its snapshot holds Wi-Fi passwords, keys and SSH settings.

The host and the test FIFO can't show what the panel shows. Have a person check flicker, ghosting and colour on the real screen.

## Secrets

- Never commit or print API keys, Wi-Fi passwords, OPDS URLs (they can contain keys), root passwords, device serials or backups.
- API keys arrive as files on storage, and ink moves them to `/etc/ink-keys` (root only), then wipes the files. Never add them to
  logs or test fixtures, and never read them from storage in new code.
- AI features must ask before sending text from a book.
- If a secret leaks, rotate it at the provider first. Removing it from the code or the history doesn't un-leak it.

## Commits

Short imperative subject, with the why in the body when it isn't obvious. No attribution lines for tools or agents.

## Security rules

- Everything from outside is hostile: EPUB files and their contents, OPDS feeds, AI and network responses, and files on USB
  storage. ink runs as root, so a parser bug is a root bug.
- Check bounds and sizes before every copy, allocation and index, and check integer arithmetic on sizes for overflow.
- Never build shell commands or file paths from outside data by string concatenation. A path from a book must stay inside that
  book's directory: refuse `..` and absolute paths, including inside archives.
- Keep TLS certificate and hostname checks on. Never send a key to anything but its provider's host.
- Secrets live only in root-only files in the system. No fallback defaults, and never log them.
- Files on USB storage can be changed by any computer it's plugged into. Nothing on storage may gain root by being there, beyond
  what's documented in the install and rescue paths.
