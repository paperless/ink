#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# scan.sh <home> -- bring titles.txt in line with the EPUB files on disk.
# Keeps entries (and their titles) for files that still exist; adds new files,
# reading title and author from the OPF.
H="$1"
T="$H/titles.txt"
N="$T.new"
: > "$N"
if [ -f "$T" ]; then
    while IFS= read -r l; do
        b="${l##*|}"
        [ -f "/mnt/onboard/$b.epub" ] && printf '%s\n' "$l" >> "$N"
    done < "$T"
fi
known() {
    grep -F -- "|$1" "$N" | while IFS= read -r l; do
        [ "${l##*|}" = "$1" ] && echo y
    done | grep -q y
}
find /mnt/onboard -type f -name '*.epub' 2>/dev/null | grep -v '/\.' | while IFS= read -r f; do
    b="${f#/mnt/onboard/}"; b="${b%.epub}"
    known "$b" && continue
    opf=$(unzip -p "$f" '*.opf' 2>/dev/null | dd bs=1024 count=1024 2>/dev/null | tr -d '\n\r')
    t=$(printf '%s' "$opf" | sed -n 's:.*<dc\:title[^>]*>\([^<]*\)<.*:\1:p' | tr -d '|')
    a=$(printf '%s' "$opf" | sed -n 's:.*<dc\:creator[^>]*>\([^<]*\)<.*:\1:p' | tr -d '|')
    [ -n "$t" ] || t="${b##*/}"
    printf '%s|%s|%s\n' "$t" "$a" "$b" >> "$N"
done
mv -f "$N" "$T"
