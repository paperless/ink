#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Run by udev (90-ink.rules) when a USB cable comes or goes. Tells ink, which listens on this pipe.
[ "$STARTUP" = 1 ] && exit 0
[ "$ACTION" = online ] && exit 0
[ "$ACTION" = offline ] && ACTION=remove
echo "usb plug $ACTION" >> /tmp/nickel-hardware-status &
