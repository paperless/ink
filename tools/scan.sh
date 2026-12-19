#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# scan.sh <home> [<storage>] -- bring titles.txt in line with the books on storage.
# Each line is title|author|path, the path with its extension. Lines for books still there are kept, with any title
# edits, and new books are added, with the title and author from an EPUB's package file.
set -eu
H=$1
T="$H/titles.txt"
N="$T.new"
trap 'rm -f "$N" "$N.paths" "$N.add"' EXIT
cd "${2:-/mnt/onboard}"
find . -type f | awk '
    /^\.\// { sub(/^\.\//,"") }
    /(^|\/)\.|[[:cntrl:]|\\]/ || tolower($0) ~ /^ink\// { next }
    tolower($0) ~ /\.(epub|kepub|txt|md|markdown|pdf|cbz)$/ { print }
' > "$N.paths"
: > "$N.add"
[ -f "$T" ] || : > "$T"
awk -F'|' -v add="$N.add" '
    FILENAME == ARGV[1] { found[$0]=1; next }
    NF == 3 {
        p=$3
        if (!(p in found)) p=p ".epub"
        if (p in found && !seen[p]++) print $1 "|" $2 "|" p
    }
    END { for (p in found) if (!(p in seen)) print p > add }
' "$N.paths" "$T" > "$N"
while IFS= read -r b; do
    t= a=
    case "$b" in
        *.[Ee][Pp][Uu][Bb]|*.[Kk][Ee][Pp][Uu][Bb])
            opf=$(unzip -p "./$b" '*.opf' 2>/dev/null | dd bs=1024 count=1024 2>/dev/null | tr -d '\n\r')
            t=$(printf '%s' "$opf" | sed -n 's:.*<dc\:title[^>]*>\([^<]*\)<.*:\1:p' | tr -d '|' | cut -c1-512)
            a=$(printf '%s' "$opf" | sed -n 's:.*<dc\:creator[^>]*>\([^<]*\)<.*:\1:p' | tr -d '|' | cut -c1-512)
            ;;
    esac
    if [ -z "$t" ]; then t=${b##*/}; t=${t%.*}; fi
    printf '%s|%s|%s\n' "$t" "$a" "$b" >> "$N"
done < "$N.add"
mv -f "$N" "$T"
