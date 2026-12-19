#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# boot-patch.sh -- make rcS start ink instead of Nickel. A gate file decides on every boot.
#
#   .kobo-ng/autostart       run ink on every boot.
#   .kobo-ng/autostart-once  run ink on the next boot only. For trial runs.
#   .kobo-ng/skip-once       boot stock once; only by hand (SSH or USB), ink has no menu for it.
#
# Safety:
#  * rcS is backed up once (rcS.ink-backup), syntax-checked, then swapped atomically.
#  * Refuses unless each anchor line appears exactly once.
#  * If ink exits, rcS restarts it, up to 3 times, then runs ink-rescue.sh (message, USB storage,
#    and Wi-Fi and SSH only where recovery-update.sh set them up) and tries again if asked to. Nickel only starts if the gate or the
#    rescue script is missing.
#  * ink runs from /tmp, so exporting /mnt/onboard over USB can't pull its code away.
#  * A failed disk check opens ink-rescue.sh --storage instead of the factory-reset screen, once
#    /usr/local/ink exists. The other two reset triggers are unchanged. /ink-test-fscorrupt makes
#    one boot act as if the check failed.
#  * Once /usr/local/ink holds inkeling and the rescue script, boot doesn't run pickel: inkeling does
#    its two useful jobs, and pickel isn't a fallback: if inkeling init fails, boot carries on to ink. Firmware updates
#    from storage and the Kobo boot animation are off.
#  * pickel should-factory-reset is a boot counter, not a health check: see docs/clara-colour.md. It is
#    skipped once /usr/local/ink exists.
#  * If storage has no bin/ink (factory reset, or deleted over USB) and the system holds a copy
#    in /usr/local/ink (recovery-update.sh), it is restored before sshd looks for ssh-enabled.
set -e
RCS=/etc/init.d/rcS
BAK=$RCS.ink-backup
NEW=$RCS.ink-new

# Already patched: build the new one from the stock backup, so the swap below stays atomic.
SRC=$RCS
if grep -q 'ink boot integration' "$RCS"; then
    [ -f "$BAK" ] || { echo "REFUSING: patched rcS with no backup" >&2; exit 1; }
    SRC=$BAK
fi

n=$(grep -c '^/usr/local/Kobo/hindenburg &' "$SRC" || true)
if [ "$n" != "1" ]; then
    echo "REFUSING: expected the hindenburg line exactly once, found $n" >&2
    exit 1
fi
n=$(grep -c '^/etc/init.d/ssh ' "$SRC" || true)
if [ "$n" != "1" ]; then
    echo "REFUSING: expected the ssh line exactly once, found $n" >&2
    exit 1
fi

n=$(grep -c '^/usr/local/Kobo/pickel should-factory-reset$' "$SRC" || true)
if [ "$n" != "1" ]; then
    echo "REFUSING: expected the should-factory-reset line exactly once, found $n" >&2
    exit 1
fi
n=$(grep -c '^if \[ \$? != 0 \] || \[ \$FS_CORRUPT == 1 \] || \[ \$FORCE_FACTORY_RESET == 1 \]; then$' "$SRC" || true)
if [ "$n" != "1" ]; then
    echo "REFUSING: expected the factory-reset test exactly once, found $n" >&2
    exit 1
fi

for pat in '^	/usr/local/Kobo/pickel init$' '^\[ ! -s /usr/local/Kobo/pickel \] && FORCE_FACTORY_RESET=1$' \
           '^/usr/local/Kobo/pickel can-upgrade$' '^CAN_UPGRADE=\$?$' '^	/etc/init.d/on-animator.sh$' \
           '^	/usr/local/Kobo/pickel disable.rtc.alarm$'; do
    n=$(grep -c "$pat" "$SRC" || true)
    if [ "$n" != "1" ]; then
        echo "REFUSING: expected exactly one line matching $pat, found $n" >&2
        exit 1
    fi
done

[ -f "$BAK" ] || { cp -p "$RCS" "$BAK"; echo "backup created: $BAK"; }

awk '
/^\t\/usr\/local\/Kobo\/pickel init$/ {
    print "\t# --- ink: inkeling replaces pickel once the system holds a copy ---"
    print "\tINK_OWN=0"
    print "\t[ -x /usr/local/ink/bin/inkeling ] && [ -x /usr/local/ink/bin/ink-rescue.sh ] && INK_OWN=1"
    print "\tif [ \"$INK_OWN\" = 1 ]; then"
    print "\t\t/usr/local/ink/bin/inkeling init"
    print "\telse"
    print "\t\t/usr/local/Kobo/pickel init"
    print "\tfi"
    next
}
/^\[ ! -s \/usr\/local\/Kobo\/pickel \] && FORCE_FACTORY_RESET=1$/ {
    print "# ink: stock rcS asked for a factory reset here if pickel was missing. ink does not need pickel, and a wipe is no answer."
    next
}
/^\/usr\/local\/Kobo\/pickel can-upgrade$/ {
    print "# ink: a stray update file on storage must not overwrite the system"
    print "if [ \"$INK_OWN\" = 1 ]; then INK_UP=0; else /usr/local/Kobo/pickel can-upgrade; INK_UP=$?; fi"
    getline
    print "CAN_UPGRADE=$INK_UP"
    next
}
/^\t\/etc\/init.d\/on-animator.sh$/ {
    print "\t# pickel init alone leaves the screen upside down; its animation is what turns it round"
    print "\t[ \"$INK_OWN\" = 1 ] || /etc/init.d/on-animator.sh"
    next
}
/^\t\/usr\/local\/Kobo\/pickel disable.rtc.alarm$/ {
    print "\tif [ \"$INK_OWN\" = 1 ]; then /usr/local/ink/bin/inkeling rtc; else /usr/local/Kobo/pickel disable.rtc.alarm; fi"
    next
}
/^\/usr\/local\/Kobo\/pickel should-factory-reset$/ {
    print "# --- ink test hook: one boot acts as if the disk check failed ---"
    print "[ -f /ink-test-fscorrupt ] && { rm -f /ink-test-fscorrupt; sync; FS_CORRUPT=1; }"
    print "# should-factory-reset counts boots in sector 0 of the eMMC and asks for a wipe on every sixth."
    print "# Only Nickel clears the count, so it would fire on a healthy ink device. Skip it, and its write."
    print "if [ \"$INK_OWN\" = 1 ] || [ ! -x /usr/local/Kobo/pickel ]; then"
    print "    INK_PICKEL=0"
    print "else"
    print "    /usr/local/Kobo/pickel should-factory-reset"
    print "    INK_PICKEL=$?"
    print "fi"
    print "# --- ink: a failed disk check opens rescue, it does not offer to erase ---"
    print "while [ $FS_CORRUPT == 1 ] && [ -x /usr/local/ink/bin/ink-rescue.sh ]; do"
    print "    sh /usr/local/ink/bin/ink-rescue.sh --storage >>/tmp/ink.log 2>&1"
    print "    dosfsck -a -w $ONBOARD_PARTITION && FS_CORRUPT=0"
    print "done"
    print "# the wipe below asks with pickel. With no pickel it would not ask, so it must not happen"
    print "[ -x /usr/local/Kobo/pickel ] || FS_CORRUPT=0"
    print "# --- end ink ---"
    next
}
/^if \[ \$\? != 0 \] \|\| \[ \$FS_CORRUPT == 1 \] \|\| \[ \$FORCE_FACTORY_RESET == 1 \]; then$/ {
    print "if [ $INK_PICKEL != 0 ] || [ $FS_CORRUPT == 1 ] || [ $FORCE_FACTORY_RESET == 1 ]; then"
    next
}
# Only the Kobo software uses dbus. And with it gone, the name on the network is ink.
/^\/bin\/dbus-uuidgen / || /^\/bin\/dbus-daemon --system &$/ || /^export DBUS_SESSION_BUS_ADDRESS=/ {
    print "[ -x /usr/local/Kobo/nickel ] && " $0
    next
}
/^\/bin\/hostname kobo$/ {
    print "if [ -x /usr/local/Kobo/nickel ]; then /bin/hostname kobo; else /bin/hostname ink; fi"
    next
}
/^\/etc\/init.d\/ssh / && !heal {
    print "# --- ink uninstall: put this file on storage over USB, and restart ---"
    print "if [ -f /mnt/onboard/.kobo-ng/uninstall ] && [ -f /etc/init.d/rcS.ink-backup ] && [ -x /usr/local/Kobo/nickel ]; then"
    print "    cp -p /etc/init.d/rcS.ink-backup /etc/init.d/rcS.new && mv /etc/init.d/rcS.new /etc/init.d/rcS"
    print "    rm -rf /usr/local/ink /etc/ink-keys /etc/ink-opds.conf /mnt/onboard/.kobo-ng/bin /mnt/onboard/.kobo-ng/autostart /mnt/onboard/.kobo-ng/uninstall"
    print "    sync"
    print "    reboot"
    print "    exit"
    print "fi"
    print "# --- end ink uninstall ---"
    print "# --- ink restore (managed by boot-patch.sh) ---"
    print "if [ -d /usr/local/ink/bin ] && [ ! -e /mnt/onboard/.kobo-ng/bin/ink ]; then"
    print "    mkdir -p /mnt/onboard/.kobo-ng/bin /mnt/onboard/.kobo"
    print "    cp -f /usr/local/ink/bin/* /mnt/onboard/.kobo-ng/bin/"
    print "    mkdir -p /mnt/onboard/ink/fonts; cp -f /usr/local/ink/fonts/* /mnt/onboard/ink/fonts/ 2>/dev/null"
    print "    touch /mnt/onboard/.kobo-ng/autostart"
    print "    # only on a device set up for it by recovery-update.sh: an install from USB doesn'"'"'t open SSH"
    print "    if [ -f /usr/local/ink/ssh-on ]; then touch /mnt/onboard/.kobo/ssh-enabled; rm -f /mnt/onboard/.kobo/ssh-disabled; fi"
    print "    sync"
    print "fi"
    print "# --- end ink restore ---"
    heal = 1
}
/^\/usr\/local\/Kobo\/hindenburg &/ && !done {
    print "# --- ink boot integration (managed by boot-patch.sh) ---"
    print "INK_D=/mnt/onboard/.kobo-ng"
    print "INK_GO=0"
    print "if [ -f $INK_D/skip-once ]; then"
    print "    rm -f $INK_D/skip-once; sync"
    print "elif [ -x $INK_D/bin/ink ] && [ -f $INK_D/autostart-once ]; then"
    print "    rm -f $INK_D/autostart-once; sync; INK_GO=1"
    print "elif [ -x $INK_D/bin/ink ] && [ -f $INK_D/autostart ]; then"
    print "    INK_GO=1"
    print "fi"
    print "# with Kobo software removed there is nothing else to run: ignore the gate files"
    print "[ -x /usr/local/Kobo/nickel ] || { [ -x $INK_D/bin/ink ] && INK_GO=1; }"
    print "if [ $INK_GO = 1 ]; then"
    print "    killall on-animator.sh 2>/dev/null"
    print "    sleep 1"
    print "    while :; do"
    print "        INK_N=0"
    print "        while [ $INK_N -lt 3 ]; do"
    print "            cp -f $INK_D/bin/ink /tmp/ink-run && chmod 755 /tmp/ink-run"
    print "            INK_T0=$(date +%s)"
    print "            # ink says when it is up. If it never does it has hung, and this counts as a crash, so rescue still comes."
    print "            # Under the 120 seconds below, or it would not count."
    print "            rm -f /tmp/ink-up"
    print "            ( sleep 110; [ -f /tmp/ink-up ] || { echo \"rcS: ink hung at start\" >>/tmp/ink.log; killall -9 ink-run; } ) &"
    print "            INK_GUARD=$!"
    print "            ( cd /; /tmp/ink-run run >>/tmp/ink.log 2>&1 )"
    print "            kill $INK_GUARD 2>/dev/null"
    print "            INK_RAN=$(( $(date +%s) - INK_T0 ))"
    print "            cp -f /tmp/ink.log $INK_D/ink.log 2>/dev/null"
    print "            killall -9 ink-run 2>/dev/null"
    print "            # a crash is ink dying soon after starting. Stopped on purpose, or after a good run, is not counted."
    print "            if [ -f /tmp/ink-hold ]; then"
    print "                echo \"rcS: ink stopped on purpose\" >>/tmp/ink.log"
    print "                while [ -f /tmp/ink-hold ]; do sleep 2; done"
    print "            elif [ $INK_RAN -ge 120 ]; then"
    print "                INK_N=0"
    print "            else"
    print "                INK_N=$((INK_N+1))"
    print "                echo \"rcS: ink exited after ${INK_RAN}s, attempt $INK_N of 3\" >>/tmp/ink.log"
    print "            fi"
    print "            sleep 2"
    print "        done"
    print "        INK_R=$INK_D/bin/ink-rescue.sh"
    print "        [ -f $INK_R ] || INK_R=/usr/local/ink/bin/ink-rescue.sh"
    print "        [ -f $INK_R ] || break"
    print "        cp -f $INK_R /tmp/ink-rescue.sh"
    print "        sh /tmp/ink-rescue.sh >>/tmp/ink.log 2>&1"
    print "    done"
    print "    killall -9 ink-run 2>/dev/null"
    print "    pkill -f boot-trace 2>/dev/null"
    print "    /tmp/ink-bin/wifi-down.sh >/dev/null 2>&1"
    print "    killall -9 wmt_launcher 2>/dev/null"
    print "fi"
    print "# nothing can run: no ink, no rescue, no Kobo software. Recovery is the only way back to a working device."
    print "if [ ! -x /usr/local/Kobo/nickel ]; then"
    print "    echo \"rcS: nothing left to run, going to recovery\" >>/tmp/ink.log"
    print "    ntx_hwconfig -S 1 -p /dev/mmcblk0p6 BootPartNo 11"
    print "    sync"
    print "    reboot"
    print "    exit"
    print "fi"
    print "# --- end ink ---"
    done = 1
}
{ print }
' "$SRC" > "$NEW"

if ! sh -n "$NEW"; then
    echo "REFUSING: patched rcS failed syntax check" >&2
    rm -f "$NEW"
    exit 1
fi
grep -q 'INK_OWN' "$NEW" && grep -q 'INK_PICKEL' "$NEW" && grep -q 'ink restore' "$NEW" && grep -q 'ink boot integration' "$NEW" || { echo "REFUSING: patch did not apply" >&2; rm -f "$NEW"; exit 1; }

chmod 755 "$NEW"
mv "$NEW" "$RCS"
sync
echo "patched $RCS"
diff "$BAK" "$RCS" || true
