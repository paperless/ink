#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# deploy.sh <ip> [--persist] -- ship the build, restart ink from /tmp, show its log.
# With INK_TEST=1 ink reads touch events from /tmp/tfifo instead of the panel.
IP="$1"
[ -n "$IP" ] || { echo "usage: deploy.sh <ip> [--persist]" >&2; exit 2; }
OUT="${TMPDIR:-/tmp}/ink-dep.$$"
b64file() {
    echo "cat > '$2.b64' <<'B64EOF'"
    gzip -9 -c "$1" | base64
    echo "B64EOF"
    echo "base64 -d '$2.b64' | gzip -d > '$2' && chmod 755 '$2'; rm -f '$2.b64'"
}
H=/mnt/onboard/.kobo-ng
# USB export unmounts storage, and anything written then lands on the system partition, hidden
# under the mount point: the device boots the old build. Every mode writes to storage, so check first.
storage_check() {
    echo "grep -q '^/dev/mmcblk0p12 /mnt/onboard vfat rw,' /proc/mounts || { echo 'REFUSING: storage is not mounted. Eject and unplug USB first.'; exit 1; }"
}
if [ "$2" = "--fonts" ]; then
    # The fonts and word lists for other scripts: 35 MB, and they don't change, so not part of a normal install.
    # On storage, where a USB computer can't confuse them with fonts for the Settings list.
    {
        storage_check
        echo "mkdir -p '$H/fonts'"
        for f in gen/fonts/script/*.tt? gen/fonts/script/*.txt; do b64file "$f" "$H/fonts/$(basename "$f").new"; echo "mv -f '$H/fonts/$(basename "$f").new' '$H/fonts/$(basename "$f")'"; done
        echo "sync; ls -la '$H/fonts'; du -sh '$H/fonts'; echo FONTS-INSTALLED"
    } > "$OUT"
    ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new \
        -o ConnectTimeout=60 -T "root@$IP" < "$OUT" 2>&1 | grep -v '^Warning'
    rm -f "$OUT"
    exit 0
fi
if [ "$2" = "--install" ]; then
    # Install for the next boot, leaving the running copy alone. This is the normal way once
    # autostart is on: killing the ink rcS started would count as a crash.
    {
        storage_check
        echo "mkdir -p '$H/bin'"
        b64file zig-out/bin/ink "$H/bin/ink.new"
        b64file zig-out/bin/inkeling "$H/bin/inkeling"
        b64file zig-out/bin/ink-pages "$H/bin/ink-pages"
        b64file gen/english.tsv "$H/bin/english.tsv"
        echo "mv -f '$H/bin/ink.new' '$H/bin/ink'"
        for t in scan wifi-up wifi-down boot-trace boot-patch boot-restore ink-rescue recovery-update ink-usb ink-plug factory-reset remove-kobo; do b64file "tools/$t.sh" "$H/bin/$t.sh"; done
        b64file gen/ca-bundle.pem "$H/bin/ca-bundle.pem"
        b64file tools/90-ink.rules "$H/bin/90-ink.rules"
        echo "rm -f '$H/bin/fbink' '$H/bin/anthropic-ca.pem'"
        echo "mkdir -p /mnt/onboard/ink/fonts"
        b64file gen/fonts/Inter-Regular.ttf /mnt/onboard/ink/fonts/Inter.ttf
        b64file gen/fonts/Inter-LICENSE.txt /mnt/onboard/ink/fonts/Inter-LICENSE.txt
        echo "rm -f /mnt/onboard/ink/THIRD_PARTY.txt"
        b64file gen/fonts/FreeSerif.ttf /mnt/onboard/ink/fonts/FreeSerif.ttf
        echo "rm -f /mnt/onboard/ink/dict/en.tsv; rmdir /mnt/onboard/ink/dict 2>/dev/null; rm -rf /usr/local/ink/dict"
        echo "sync; md5sum $H/bin/ink | cut -c1-32; echo INSTALLED"
    } > "$OUT"
    ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new \
        -o ConnectTimeout=60 -T "root@$IP" < "$OUT" 2>&1 | grep -v '^Warning'
    rm -f "$OUT"
    exit 0
fi
{
    storage_check
    # the stock UI, if a reboot brought it back: two interfaces fight over the screen
    echo "mkdir -p '$H/bin'; touch /tmp/ink-hold"   # rcS waits instead of restarting ink
    # gently: kill -9 can stop Nickel in the middle of writing to storage
    echo "for p in sickel-launcher strickel-launcher fontickel-launcher hindenburg sickel strickel fontickel adobehost nickel; do pkill -TERM -f /usr/local/Kobo/\$p 2>/dev/null; done; sleep 4; pkill -TERM dhcpcd-dbus 2>/dev/null; sync"
    echo "for p in sickel strickel fontickel hindenburg nickel adobehost; do pkill -9 -f /usr/local/Kobo/\$p 2>/dev/null; done"
    echo "pkill -9 -f 'ink ' 2>/dev/null; pkill -9 -f 'ink-run' 2>/dev/null; sleep 1; rm -f /tmp/ink"
    # Killing the ink rcS started makes rcS carry on and start Nickel: stop that too. To get
    # back to a clean boot with Wi-Fi owned by ink, reboot after deploying.
    echo "sleep 2; for p in sickel strickel fontickel hindenburg nickel adobehost; do pkill -TERM -f /usr/local/Kobo/\$p 2>/dev/null; done; pkill -TERM dhcpcd-dbus 2>/dev/null; sleep 2; sync"
    b64file zig-out/bin/ink /tmp/ink
    b64file zig-out/bin/inkeling "$H/bin/inkeling"
    b64file zig-out/bin/ink-pages "$H/bin/ink-pages"
    b64file gen/english.tsv "$H/bin/english.tsv"
    b64file gen/ca-bundle.pem "$H/bin/ca-bundle.pem"
    b64file tools/90-ink.rules "$H/bin/90-ink.rules"
    for t in scan wifi-up wifi-down boot-trace ink-rescue recovery-update ink-usb ink-plug factory-reset remove-kobo; do b64file "tools/$t.sh" "$H/bin/$t.sh"; done
    b64file tools/boot-patch.sh "$H/bin/boot-patch.sh"
    b64file tools/boot-restore.sh "$H/bin/boot-restore.sh"
    [ "$2" = "--persist" ] && echo "cp -f /tmp/ink $H/bin/ink; chmod 755 $H/bin/ink; sync"
    if [ -n "$INK_TEST" ]; then
        echo "rm -f /tmp/tfifo; mkfifo /tmp/tfifo; (sleep 100000 > /tmp/tfifo) >/dev/null 2>&1 &"
        echo "cd /; INK_TOUCH_DEV=/tmp/tfifo nohup /tmp/ink run > /tmp/run.log 2>&1 &"
    else
        echo "cd /; nohup /tmp/ink run > /tmp/run.log 2>&1 &"
    fi
    echo "sleep 6; cat /tmp/run.log; pgrep -f 'ink run' >/dev/null && echo ALIVE"
} > "$OUT"
ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new \
    -o ConnectTimeout=60 -T "root@$IP" < "$OUT" 2>&1 | grep -v '^Warning'
rm -f "$OUT"
