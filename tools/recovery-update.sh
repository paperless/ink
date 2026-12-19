#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# recovery-update.sh -- make a factory reset come back to this working system.
#
# A reset boots p11, which reformats p10 (system) and p12 (storage), unpacks /upgrade/fs.tgz and
# db.tgz, and reflashes the bootloader and kernel from /upgrade/mt8113t-ntx/<board>. The stock
# fs.tgz is old firmware with no SSH, and its kernel doesn't match today's Wi-Fi modules. So:
#  * fs.tgz becomes a snapshot of this system (patched rcS, ink in /usr/local/ink, Wi-Fi settings,
#    SSH keys, book sync settings). rcS restores ink and ssh-enabled to storage on the first boot.
#  * the board directory is renamed, which makes the reflash step skip itself: the kernel, bootloader
#    and TEE already on the device stay. p11's own rcS is not changed.
# The originals are kept as fs.stock.tgz and <board>.stock. Rerun after changing ink or its settings.
# The snapshot holds secrets (Wi-Fi password, SSH keys, API keys, book server URL): it stays on the device.
set -e
H=/mnt/onboard/.kobo-ng
UP=/tmp/rec/upgrade
BOARD=mt8113t-ntx/E60T00-D0x00-ON
SNAP=/tmp/snap

grep -q 'ink restore' /etc/init.d/rcS || { echo "REFUSING: rcS is not patched" >&2; exit 1; }
[ -f "$H/autostart" ] || { echo "REFUSING: autostart is not on" >&2; exit 1; }
[ -x "$H/bin/ink" ] || { echo "REFUSING: no bin/ink" >&2; exit 1; }
[ -x "$H/bin/inkeling" ] || { echo "REFUSING: no inkeling" >&2; exit 1; }
[ -f "$H/bin/ink-rescue.sh" ] || { echo "REFUSING: no ink-rescue.sh" >&2; exit 1; }
grep -q 'INK_OWN' /etc/init.d/rcS || { echo "REFUSING: rcS predates the storage rescue" >&2; exit 1; }
[ ! -e /ink-test-fscorrupt ] || { echo "REFUSING: remove /ink-test-fscorrupt first" >&2; exit 1; }
[ ! -e /ink-fsck-on ] || { echo "REFUSING: remove /ink-fsck-on first" >&2; exit 1; }
[ ! -e /usr/local/.kobo-removed ] || { echo "REFUSING: remove-kobo.sh is mid-way: commit or roll back first" >&2; exit 1; }

cleanup() { cd /; umount "$SNAP" 2>/dev/null; umount /tmp/rec 2>/dev/null; sync; }
trap cleanup EXIT

rm -rf /usr/local/ink
mkdir -p /usr/local/ink/bin /usr/local/ink/fonts /usr/local/ink/script-fonts
touch /usr/local/ink/ssh-on
cp -f "$H"/bin/* /usr/local/ink/bin/
cp -f /mnt/onboard/ink/fonts/* /usr/local/ink/fonts/ 2>/dev/null || true
# fonts and word lists for other scripts, apart from the fonts the rcS restore puts in the Settings list
cp -f "$H"/fonts/* /usr/local/ink/script-fonts/ 2>/dev/null || true
sync

mkdir -p "$SNAP" /tmp/rec
mount -o bind / "$SNAP"
mount -t ext4 -o rw /dev/mmcblk0p11 /tmp/rec
[ -f "$UP/db.tgz" ] && [ -d "$UP/mt8113t-ntx" ] || { echo "REFUSING: unexpected recovery layout" >&2; exit 1; }

rm -f "$UP/fs.new.tgz"
echo "snapshot: $(date)"
( cd "$SNAP" && tar czf "$UP/fs.new.tgz" . )
sync
echo "verify: $(date)"
gunzip -t "$UP/fs.new.tgz"
tar tzf "$UP/fs.new.tgz" > /tmp/fs.list
want=$( cd "$SNAP" && find . | wc -l ); got=$(wc -l < /tmp/fs.list)
echo "entries: tree=$want tar=$got"
[ "$want" -eq "$got" ] || { echo "REFUSING: snapshot does not match the tree" >&2; exit 1; }
for f in usr/sbin/sshd etc/init.d/ssh etc/init.d/rcS usr/local/ink/bin/inkeling usr/bin/wmt_loader sbin/init bin/busybox; do
    grep -qx "./$f" /tmp/fs.list || { echo "REFUSING: snapshot lacks $f" >&2; exit 1; }
done
a=$(tar xzOf "$UP/fs.new.tgz" ./usr/local/ink/bin/ink | md5sum | cut -c1-32)
b=$(md5sum < "$H/bin/ink" | cut -c1-32)
[ "$a" = "$b" ] || { echo "REFUSING: ink in the snapshot differs" >&2; exit 1; }
tar xzOf "$UP/fs.new.tgz" ./etc/init.d/rcS | grep -q 'ink restore' || { echo "REFUSING: rcS in the snapshot is stock" >&2; exit 1; }

# A reset should give ink's name and nothing of Kobo's on storage. Originals kept, as with fs.tgz.
RCR=/tmp/rec/etc/init.d/rcS
[ -e "$RCR.stock" ] || cp -p "$RCR" "$RCR.stock"
if [ "$(grep -c 'mkfs.vfat -n KOBOeReader' "$RCR.stock")" = 1 ]; then
    sed 's/mkfs.vfat -n KOBOeReader/mkfs.vfat -n ink/' "$RCR.stock" > "$RCR.new"
    sh -n "$RCR.new" || { echo "REFUSING: recovery rcS failed its syntax check" >&2; rm -f "$RCR.new"; exit 1; }
    # exactly one line differs: compare with that line taken out of both
    [ "$(grep -v 'mkfs.vfat -n ' "$RCR.stock" | md5sum)" = "$(grep -v 'mkfs.vfat -n ' "$RCR.new" | md5sum)" ] || { echo "REFUSING: recovery rcS changed more than the label" >&2; rm -f "$RCR.new"; exit 1; }
    chmod 755 "$RCR.new"
    mv -f "$RCR.new" "$RCR"
fi
if [ ! -e "$UP/db.stock.tgz" ]; then
    mkdir -p /tmp/db-empty/ink
    ( cd /tmp/db-empty && tar czf "$UP/db.new.tgz" . )
    gunzip -t "$UP/db.new.tgz" || { echo "REFUSING: the empty storage archive is bad" >&2; exit 1; }
    mv "$UP/db.tgz" "$UP/db.stock.tgz"
    mv "$UP/db.new.tgz" "$UP/db.tgz"
    rm -rf /tmp/db-empty
fi

[ -e "$UP/fs.stock.tgz" ] || mv "$UP/fs.tgz" "$UP/fs.stock.tgz"
mv -f "$UP/fs.new.tgz" "$UP/fs.tgz"
[ -e "$UP/$BOARD.stock" ] || { [ ! -d "$UP/$BOARD" ] || mv "$UP/$BOARD" "$UP/$BOARD.stock"; }
sync
ls -la "$UP" "$UP/mt8113t-ntx"
echo "RECOVERY UPDATED $(date)"
