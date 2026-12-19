#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# install.sh [<path to the Kobo>]: put ink on a stock Kobo connected by USB. See INSTALL.md.
# Copies two things to the Kobo. The Kobo itself does the rest when you eject it.
set -e
PKG=zig-out/KoboRoot.tgz
[ -f "$PKG" ] || { echo "No $PKG. Run: zig build package" >&2; exit 1; }
V=$1
if [ -z "$V" ]; then
    for d in /Volumes/KOBOeReader /media/*/KOBOeReader /run/media/*/KOBOeReader; do [ -d "$d/.kobo" ] && V=$d && break; done
fi
[ -n "$V" ] || { echo "Can't find the Kobo. Connect it, tap Connect on its screen, and try again, or pass its path." >&2; exit 1; }
[ -d "$V/.kobo" ] || { echo "$V doesn't look like a Kobo: it has no .kobo folder." >&2; exit 1; }
# Never print the version record. Its first field identifies the individual device.
[ -f "$V/.kobo/version" ] && awk -F, '
    NR == 1 { sub(/\r$/, ""); ok = NF >= 4 && $NF == "00000000-0000-0000-0000-000000000393" }
    END { exit !(NR == 1 && ok) }
' "$V/.kobo/version" || { echo "This doesn't look like a Clara Colour, so nothing was copied." >&2; exit 1; }
echo "Copying ink to $V ..."
cp "$PKG" "$V/.kobo/KoboRoot.tgz.part"
mkdir -p "$V/.kobo/upgrade"
mv "$V/.kobo/KoboRoot.tgz.part" "$V/.kobo/KoboRoot.tgz"
sync
echo "Done. Eject the Kobo safely and unplug it. It installs and restarts by itself, which takes about a minute."
echo "If it comes back to the normal Kobo screen, ink-install.log on its storage says why."
