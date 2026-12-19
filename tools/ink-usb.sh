#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# ink-usb.sh add|remove: lend the storage partition to a computer over USB, or take it back.
G=/sys/kernel/config/usb_gadget/g1
PART=/dev/mmcblk0p12
case "$1" in
add)
    mkdir -p "$G/strings/0x409" "$G/configs/c.1/strings/0x409" "$G/functions/mass_storage.0/lun.0"
    sync
    umount -l /mnt/onboard
    echo 0x2237 > "$G/idVendor"     # the hardware's USB vendor id: computers expect it of this device
    echo 0x4236 > "$G/idProduct"
    echo ink > "$G/strings/0x409/serialnumber"
    echo ink > "$G/strings/0x409/manufacturer"
    echo ink > "$G/strings/0x409/product"
    echo ink > "$G/configs/c.1/strings/0x409/configuration"
    echo "$PART" > "$G/functions/mass_storage.0/lun.0/file"
    [ -e "$G/configs/c.1/mass_storage.0" ] || ln -s "$G/functions/mass_storage.0" "$G/configs/c.1"
    echo 11211000.usb > "$G/UDC"
    ;;
remove)
    echo "" > "$G/UDC"
    dosfsck -a -w "$PART" || dosfsck -a -w "$PART" || dosfsck -a -w "$PART" || dosfsck -a -w "$PART"
    mount -o noatime,nodiratime,shortname=mixed,utf8 -t vfat "$PART" /mnt/onboard
    ( sleep 1; rm -rf /mnt/onboard/fsck* /mnt/onboard/FSCK* ) &
    ;;
*) echo "usage: ink-usb.sh add|remove" >&2; exit 2 ;;
esac
