#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# boot-trace.sh -- flight recorder. Started by ink only when .kobo-ng/boot-trace exists.
# Snapshots logs to the root filesystem, synced every second, so they survive a hard
# reset. Stops by itself after 5 minutes. Read /ink-trace afterwards.
T=/ink-trace
rm -rf "$T.prev"; [ -d "$T" ] && mv "$T" "$T.prev"
mkdir -p "$T"
i=0
while [ $i -lt 300 ]; do
    dmesg | tail -n 500 > "$T/dmesg.new" && mv -f "$T/dmesg.new" "$T/dmesg"
    cp -f /tmp/ink.log "$T/ink.log" 2>/dev/null
    cp -f /tmp/ink-wifi.log "$T/wifi.log" 2>/dev/null
    {
        date; cut -d' ' -f1 /proc/uptime; ps | grep -E 'wmt_|wpa_|dhcpcd|ink|udev' | grep -v grep
        ls -la /dev/stpwmt /dev/wmtWifi /proc/driver/wmt_dbg 2>&1
        grep -E 'stp|wmt' /proc/devices
        echo "led brightness=$(cat /sys/class/leds/LED/brightness) trigger=$(cat /sys/class/leds/LED/trigger)"
        for p in $(pgrep wmt_launcher); do echo "launcher $p wchan=$(cat /proc/$p/wchan 2>/dev/null) state=$(grep State /proc/$p/status)"; ls -l /proc/$p/fd 2>/dev/null | cut -c40-; done
    } > "$T/last" 2>&1
    sync
    sleep 1
    i=$((i+1))
done
