#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# update.sh [<path to the Kobo>]: copy a new build onto a Kobo already running ink. See INSTALL.md.
# ink starts from storage, so this is all an update takes. It doesn't touch the system partition.
set -e
[ -f zig-out/bin/ink ] && [ -f zig-out/bin/inkeling ] && [ -f zig-out/bin/ink-pages ] && [ -s gen/english.tsv ] && [ -f gen/ca-bundle.pem ] || { echo "Build it first: zig build" >&2; exit 1; }
V=$1
if [ -z "$V" ]; then
    for d in /Volumes/* /media/*/* /run/media/*/*; do [ -f "$d/.kobo-ng/bin/ink" ] && V=$d && break; done
fi
[ -n "$V" ] || { echo "Can't find ink on a connected Kobo. In ink, open Settings > USB storage, or pass its path." >&2; exit 1; }
B=$V/.kobo-ng/bin
[ -d "$B" ] || { echo "$V doesn't look like a Kobo running ink: it has no .kobo-ng/bin folder." >&2; exit 1; }
echo "Updating ink on $V ..."
put() { cp "$1" "$B/$2.new" && mv -f "$B/$2.new" "$B/$2"; }
for t in scan wifi-up wifi-down boot-trace ink-rescue ink-usb ink-plug factory-reset; do put "tools/$t.sh" "$t.sh"; done
put gen/english.tsv english.tsv
put gen/ca-bundle.pem ca-bundle.pem
put zig-out/bin/inkeling inkeling
put zig-out/bin/ink-pages ink-pages
put zig-out/bin/ink ink      # last: it's what makes this a new version
sync
echo "Done. Eject the Kobo safely, then restart it with Settings > Restart or power off."
