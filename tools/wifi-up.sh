#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# wifi-up.sh -- bring Wi-Fi up with no Nickel. Safe to run when it is already up.
# The sequence is Nickel's, from libnickel's strings and KOReader's enable-wifi.sh.
PLATFORM=mt8113t-ntx
IF=wlan0
MOD=wlan_drv_gen4m
DIR=/drivers/$PLATFORM/mt66xx
echo "wifi-up: $(date)"
ifconfig lo 127.0.0.1 up 2>/dev/null

dhcp() {
    pgrep dhcpcd >/dev/null 2>&1 || dhcpcd -z "$IF" >/dev/null 2>&1 &
}

if wpa_cli -i "$IF" ping 2>/dev/null | grep -q PONG; then
    echo "wifi-up: supplicant already running"
    dhcp
    exit 0
fi

asneeded() {
    grep -q "^$1 " /proc/modules || { insmod "$DIR/$1.ko"; usleep 250000; }
}
echo "wifi-up: modules"; sync
asneeded wmt_drv
asneeded wmt_chrdev_wifi
asneeded wmt_cdev_bt
asneeded "$MOD"

# wmt_loader is what registers the chip driver (major 190, /dev/stpwmt). Nickel runs it at
# first bring-up; KOReader's script doesn't need to because Nickel already has. Only once
# per boot: it isn't there to be run twice.
if ! grep -q mtk_stp_wmt /proc/devices; then
    echo "wifi-up: loader"; sync
    /usr/bin/wmt_loader >/dev/null 2>&1 &
fi
n=0; while ! grep -q mtk_stp_wmt /proc/devices && [ $n -lt 40 ]; do usleep 250000; n=$((n+1)); done

# udev makes the node, but was seen failing to fork on a cold boot
n=0; while [ ! -e /dev/stpwmt ] && [ $n -lt 12 ]; do usleep 250000; n=$((n+1)); done
if [ ! -e /dev/stpwmt ]; then
    maj=$(awk '$2 == "mtk_stp_wmt" { print $1 }' /proc/devices)
    echo "wifi-up: no /dev/stpwmt from udev, major=$maj"
    [ -n "$maj" ] && mknod /dev/stpwmt c "$maj" 0
fi

echo "wifi-up: launcher"; sync
pgrep wmt_launcher >/dev/null 2>&1 || {
    /usr/bin/wmt_launcher -p /lib/firmware >/dev/null 2>&1 &
}

# wmt_dbg appears once the driver is up. Powering the chip without it is what reset the
# whole device on a cold boot: if it never comes, no Wi-Fi this time, nothing worse.
n=0; while [ ! -e /proc/driver/wmt_dbg ] && [ $n -lt 80 ]; do usleep 250000; n=$((n+1)); done
if [ ! -e /proc/driver/wmt_dbg ]; then
    echo "wifi-up: FAILED, chip driver never came up; not powering the chip"
    sync
    exit 1
fi
echo "wifi-up: loader attached after $n ticks"

echo "wifi-up: lpbk"; sync
echo "0xDB9DB9" >/proc/driver/wmt_dbg
echo "7 9 0" >/proc/driver/wmt_dbg
sleep 1
echo "0xDB9DB9" >/proc/driver/wmt_dbg
echo "7 9 1" >/proc/driver/wmt_dbg

if [ ! -e /dev/wmtWifi ]; then
    maj=$(awk '$2 == "mtk_wmt_wifi_chrdev" { print $1 }' /proc/devices)
    [ -n "$maj" ] && mknod /dev/wmtWifi c "$maj" 0
fi
echo "wifi-up: power"; sync
# power the chip; the firmware loader can lag on a cold boot, so retry
n=0
while [ $n -lt 15 ]; do
    [ -e /dev/wmtWifi ] && echo 1 >/dev/wmtWifi 2>/dev/null
    sleep 1
    [ -e "/sys/class/net/$IF" ] && break
    n=$((n+1))
done
[ -e "/sys/class/net/$IF" ] || { echo "wifi-up: FAILED, no $IF"; exit 1; }

echo "wifi-up: interface"; sync
sleep 1
ifconfig "$IF" up
pgrep wpa_supplicant >/dev/null 2>&1 ||
    wpa_supplicant -D nl80211 -s -i "$IF" -c /etc/wpa_supplicant/wpa_supplicant.conf -C /var/run/wpa_supplicant -B
dhcp
echo "wifi-up: done"
# keep the clock honest: nothing else does without Nickel
# bounded, and only one: ntpd -q waits forever with no network, and these would pile up
pgrep ntpd >/dev/null 2>&1 || ( sleep 20; timeout 60 ntpd -q -n -p pool.ntp.org >/dev/null 2>&1 && hwclock -w -u ) &
