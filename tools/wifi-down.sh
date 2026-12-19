#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# wifi-down.sh -- power Wi-Fi off before suspend. The modules stay loaded on this
# platform: they are only ever loaded once.
IF=wlan0
echo "wifi-down: $(date)"
pgrep dhcpcd >/dev/null 2>&1 && dhcpcd -k "$IF" >/dev/null 2>&1
pkill dhcpcd 2>/dev/null
pkill ntpd 2>/dev/null
wpa_cli -i "$IF" terminate >/dev/null 2>&1
sleep 1
ifconfig "$IF" down 2>/dev/null
echo 0 >/dev/wmtWifi 2>/dev/null
exit 0
