#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# boot-restore.sh -- undo boot-patch.sh, returning rcS to stock.
set -e
RCS=/etc/init.d/rcS
BAK=$RCS.ink-backup

if [ ! -f "$BAK" ]; then
    echo "no backup at $BAK; nothing to restore" >&2
    exit 1
fi
cp -p "$BAK" "$RCS"
sync
echo "restored $RCS from $BAK"
echo "ink lines left in rcS: $(grep -c 'ink boot integration' "$RCS" || true)"
