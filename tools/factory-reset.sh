#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# factory-reset.sh check|arm|disarm. The next boot, once armed, runs the recovery partition: it erases
# the system and storage and reinstalls what recovery holds. Refuses unless recovery looks whole.
RECOVERY=/dev/mmcblk0p11
HWCFG=/dev/mmcblk0p6
check() {
    M=/tmp/rec-check; mkdir -p "$M"
    mount -t ext4 -o ro,noload "$RECOVERY" "$M" || { echo "recovery won't mount"; rmdir "$M"; return 1; }
    ok=0
    [ -x "$M/etc/init.d/rcS" ] && [ -s "$M/upgrade/fs.tgz" ] && [ -s "$M/upgrade/db.tgz" ] && gunzip -t "$M/upgrade/fs.tgz" && ok=1
    [ "$ok" = 1 ] || echo "recovery is missing files, or they are damaged"
    umount "$M"; rmdir "$M"
    [ "$ok" = 1 ]
}
case "$1" in
check) check && echo "recovery ok" ;;
arm) check && ntx_hwconfig -S 1 -p "$HWCFG" BootPartNo 11 && sync && echo armed ;;
disarm) ntx_hwconfig -S 1 -p "$HWCFG" BootPartNo 10 && sync && echo disarmed ;;
*) echo "usage: factory-reset.sh check|arm|disarm" >&2; exit 2 ;;
esac
