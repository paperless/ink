#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs once on the Kobo, as /etc/init.d/upgrade-wifi.sh. The stock rcS calls that right after unpacking
# KoboRoot.tgz, if .kobo/upgrade exists. It patches rcS to start ink, or backs out and leaves stock boot as it was.
# Next, rcS removes .kobo/upgrade and KoboRoot.tgz and restarts; the patched rcS then copies ink onto storage.
LOG=/mnt/onboard/ink-install.log
exec >>"$LOG" 2>&1
# The stock rcS sets the next boot to the recovery partition while it unpacks an update, as a guard against a failed one,
# and only sets it back after this script. Recovery erases everything. The unpacking is done, so set it back now,
# and a power cut from here on can't wipe the device. Every step below leaves the system bootable.
ntx_hwconfig -S 1 -p /dev/mmcblk0p6 BootPartNo 10
sync
echo "ink install: $(date)"

back_out() {
    echo "NOT INSTALLED: $1"
    echo "Your Kobo will start normally. Nothing else was changed."
    rm -rf /usr/local/ink
    rm -f /etc/init.d/upgrade-wifi.sh
    sync
    exit 0
}

MODEL=$(/bin/kobo_config.sh 2>/dev/null)
[ "$MODEL" = spaColour ] || back_out "this is a '$MODEL', and ink only supports the Clara Colour (spaColour)"
[ -x /usr/local/ink/bin/ink ] && [ -x /usr/local/ink/bin/inkeling ] && [ -x /usr/local/ink/bin/ink-rescue.sh ] || back_out "the package is incomplete"
sh /usr/local/ink/bin/boot-patch.sh || back_out "this firmware's boot script isn't one ink knows how to patch"
rm -f /etc/init.d/upgrade-wifi.sh
sync
echo "installed. Restarting into ink."
