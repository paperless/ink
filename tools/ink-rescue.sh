#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# ink-rescue.sh -- the boot's way out when something is wrong. Nothing here erases anything.
#
#   ink-rescue.sh            ink failed three times. Replaces Nickel.
#   ink-rescue.sh --storage  storage failed the disk check, before it is mounted. Replaces the
#                            factory-reset screen. Tools come from /usr/local/ink.
#
# Says so on screen and offers storage over USB. Returning makes rcS check or try again: press the
# power button. On a device set up for SSH by recovery-update.sh, it also brings up Wi-Fi and SSH, and
# `touch /tmp/ink-retry` over SSH does the same as the button. An install from USB never opens SSH.
H=/mnt/onboard/.kobo-ng
B=/tmp/ink-bin
MODE=ink
if [ "$1" = "--storage" ]; then
    MODE=storage
    B=/usr/local/ink/bin
else
    # the tools from storage if they're there, or the system's copy, which holds them all
    [ -f "$H/bin/inkeling" ] || H=/usr/local/ink
    mkdir -p "$B"
    cp -f "$H"/bin/inkeling "$H"/bin/ink-usb.sh "$H"/bin/factory-reset.sh "$H"/bin/wifi-up.sh "$H"/bin/wifi-down.sh "$B"/ 2>/dev/null
    chmod 755 "$B"/* 2>/dev/null
    sync
fi

show() {
    if [ "$MODE" = storage ]; then
        "$B/inkeling" say "Storage needs repair" "The disk check failed. Nothing erased." "" "Connect USB to copy your files off," "then repair or format the disk." "" "$1" "" "Press the power button to try again."
    else
        "$B/inkeling" say "ink could not start" "It tried three times." "" "Connect a USB cable to reach your files." "" "$1" "" "Press the power button to try again."
    fi
}

echo "rescue($MODE): $(date)"
if [ -f /usr/local/ink/ssh-on ]; then
    if [ "$MODE" = storage ]; then
        # rcS hasn't got as far as starting sshd
        mkdir -p /dev/pts /var/empty
        grep -q ' /dev/pts ' /proc/mounts || /bin/mount -t devpts none /dev/pts -o mode=0622
        pidof sshd >/dev/null 2>&1 || /usr/sbin/sshd
    fi
    show "Starting Wi-Fi..."
    "$B/wifi-up.sh" >>/tmp/ink.log 2>&1
    n=0; IP=
    while [ $n -lt 30 ] && [ -z "$IP" ]; do
        IP=$(wpa_cli -i wlan0 status 2>/dev/null | sed -n 's/^ip_address=//p'); n=$((n+1)); sleep 1
    done
    if [ -n "$IP" ]; then show "SSH: root@$IP"; else show "No Wi-Fi."; fi
else
    show ""
fi

"$B/ink-usb.sh" add

rm -f /tmp/ink-retry
( dd if=/dev/input/event2 of=/dev/null bs=16 count=1 2>/dev/null; touch /tmp/ink-retry ) &
KEY=$!
while [ ! -f /tmp/ink-retry ]; do sleep 1; done
rm -f /tmp/ink-retry
kill $KEY 2>/dev/null; pkill -f 'if=/dev/input/event2' 2>/dev/null

"$B/inkeling" say "Checking..."
if [ "$MODE" = storage ]; then
    # rcS runs the disk check itself. The stock remove action would do it too, and then call
    # reboot, which hangs under rcS; just take storage back from the computer.
    echo "" > /sys/kernel/config/usb_gadget/g1/UDC
    sleep 2
else
    "$B/ink-usb.sh" remove
    # asked for from a computer, because nothing else here can: only with ink not starting
    if [ -f /mnt/onboard/.kobo-ng/factory-reset ]; then
        rm -f /mnt/onboard/.kobo-ng/factory-reset; sync
        "$B/inkeling" say "Factory reset" "Erasing everything and reinstalling. This takes a few minutes."
        "$B/factory-reset.sh" arm && reboot -f
    fi
    sleep 2
fi
echo "rescue($MODE): retrying"
