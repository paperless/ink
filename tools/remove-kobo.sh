#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# remove-kobo.sh check|move|rollback|commit: take Kobo's software off the device, in stages.
#   check     can this be done safely?
#   move      set it aside, and start using ink's own USB events. Then restart and test.
#   rollback  put it all back.
#   commit    delete what was set aside. After this the only way back to Kobo's software is a factory reset.
ASIDE=/usr/local/.kobo-removed
ASIDE_S=/mnt/onboard/.kobo-removed
SYSTEM="/usr/local/Kobo /usr/local/Trolltech /usr/local/Qt-5.2.1-arm /etc/images /lib/udev/rules.d/kobo.rules"
RULES=/etc/udev/rules.d/90-ink.rules
HERE=/usr/local/ink/bin

fail() { echo "REFUSING: $1" >&2; exit 1; }
preflight() {
    grep -q INK_OWN /etc/init.d/rcS || fail "rcS isn't patched for ink"
    for f in ink inkeling ink-rescue.sh ink-usb.sh ink-plug.sh 90-ink.rules factory-reset.sh wifi-up.sh; do [ -e "$HERE/$f" ] || fail "$HERE/$f is missing"; done
    [ -x /mnt/onboard/.kobo-ng/bin/ink ] || fail "no ink on storage"
    [ -f /mnt/onboard/.kobo-ng/autostart ] || fail "autostart is off"
    sh "$HERE/factory-reset.sh" check || fail "recovery isn't usable, and it would be the only way back"
    [ -f /mnt/onboard/.kobo/ssh-enabled ] && echo "note: keeping .kobo/ssh-enabled, or SSH stops at the next boot"
}
case "$1" in
check) preflight; echo "ok to move" ;;
move)
    preflight
    [ -e "$ASIDE" ] && fail "already moved: rollback or commit first"
    mkdir -p "$ASIDE" "$ASIDE_S"
    for p in $SYSTEM; do [ -e "$p" ] && { mkdir -p "$ASIDE$(dirname "$p")"; mv "$p" "$ASIDE$p"; }; done
    # everything in .kobo but the file that turns SSH on
    mkdir -p "$ASIDE_S/.kobo"
    for p in /mnt/onboard/.kobo/* ; do [ "$p" = /mnt/onboard/.kobo/ssh-enabled ] || [ ! -e "$p" ] || mv "$p" "$ASIDE_S/.kobo/"; done
    [ -e /mnt/onboard/.kobo-images ] && mv /mnt/onboard/.kobo-images "$ASIDE_S/"
    cp -f "$HERE/90-ink.rules" "$RULES"
    udevadm control --reload-rules 2>/dev/null
    sync
    echo "moved. Restart and test, then commit or rollback."
    ;;
rollback)
    [ -e "$ASIDE" ] || fail "nothing is set aside"
    for p in $SYSTEM; do [ -e "$ASIDE$p" ] && { mkdir -p "$(dirname "$p")"; mv "$ASIDE$p" "$p"; }; done
    rm -f "$RULES"
    if [ -d "$ASIDE_S/.kobo" ]; then for p in "$ASIDE_S"/.kobo/*; do [ -e "$p" ] && mv "$p" /mnt/onboard/.kobo/; done; fi
    [ -e "$ASIDE_S/.kobo-images" ] && mv "$ASIDE_S/.kobo-images" /mnt/onboard/
    rm -rf "$ASIDE" "$ASIDE_S"
    udevadm control --reload-rules 2>/dev/null
    sync
    echo "rolled back."
    ;;
commit)
    [ -e "$ASIDE" ] || fail "nothing is set aside"
    rm -rf "$ASIDE" "$ASIDE_S"
    sync
    echo "removed."
    ;;
*) echo "usage: remove-kobo.sh check|move|rollback|commit" >&2; exit 2 ;;
esac
