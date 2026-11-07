#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generates the Chinese and Japanese input data: key<TAB>candidates, byte-sorted, most likely first.
   mkime.py <dir with the sources> <out dir>

Sources: jieba dict.txt (MIT), phrase-pinyin-data large_pinyin.txt (MIT), pinyin-data pinyin.txt (MIT),
OpenCC STCharacters.txt and STPhrases.txt (Apache-2.0), mozc dictionary_oss dictionary0?.txt (BSD, IPAdic).
"""
import sys, re, glob, unicodedata as U, collections
src, out = sys.argv[1], sys.argv[2]
MAX_C = 14

def plain(py):
    # ü is typed v, so it goes first: taking the tones off would also take its dots
    for c in 'üǖǘǚǜ': py = py.replace(c, 'v')
    s = U.normalize('NFD', py)
    return ''.join(c for c in s if not U.combining(c)).lower()

freq = {}
for l in open(f"{src}/dict.txt", encoding='utf-8'):
    p = l.split()
    if len(p) >= 2 and re.fullmatch(r'[㐀-鿿]+', p[0]): freq[p[0]] = int(p[1])
char_py = {}
for l in open(f"{src}/pinyin.txt", encoding='utf-8'):
    m = re.match(r'U\+([0-9A-F]+): (\S+)', l)
    if not m: continue
    ch = chr(int(m.group(1), 16))
    char_py[ch] = [plain(x) for x in m.group(2).split(',')]
word_py = {}
for l in open(f"{src}/large_pinyin.txt", encoding='utf-8'):
    if l.startswith('#') or ':' not in l: continue
    w, py = l.split(':', 1)
    word_py[w.strip()] = ''.join(plain(x) for x in py.split('#')[0].split())

words = sorted((w for w in freq if len(w) >= 2 and len(w) <= 6), key=lambda w: -freq[w])[:90000]
entries = collections.defaultdict(list)     # key -> [(freq, word)]
for w in words:
    if w in word_py: k = word_py[w]
    elif all(c in char_py for c in w): k = ''.join(char_py[c][0] for c in w)
    else: continue
    if re.fullmatch(r'[a-z]+', k): entries[k].append((freq[w], w))
singles = collections.defaultdict(list)
for c, pys in char_py.items():
    f = freq.get(c)
    if f is None and not ('一' <= c <= '鿿'): continue
    for i, py in enumerate(pys):
        if re.fullmatch(r'[a-z]+', py):
            # a character's rarer readings shouldn't outrank what that syllable usually means
            g = (f or 0) // (1 if i == 0 else 30)
            entries[py].append((g, c))
            if g: singles[py].append((g, c))
# part of a syllable shows its likely characters
prefix = collections.defaultdict(list)
for py, cs in singles.items():
    for n in range(1, len(py)):
        prefix[py[:n]] += cs
for k, cs in prefix.items():
    have = {c for _, c in entries.get(k, [])}
    # after anything that is exactly this key
    entries[k] += [(g - 10**12, c) for g, c in sorted(set(cs), reverse=True)[:MAX_C] if c not in have]

def write(name, ent):
    lines = []
    for k in sorted(ent, key=lambda s: s.encode()):
        seen, c = set(), []
        for _, w in sorted(ent[k], key=lambda x: -x[0]):
            if w not in seen: seen.add(w); c.append(w)
        lines.append(k + '\t' + ' '.join(c[:MAX_C]) + '\n')
    with open(f"{out}/{name}", 'w', encoding='utf-8', newline='\n') as f: f.writelines(lines)
    print(name, len(lines), sum(len(x.encode()) for x in lines))
write('ime-zh.txt', entries)

# traditional, through OpenCC: phrases first, longest match
st_c, st_p = {}, {}
for fn, d in (('STCharacters.txt', st_c), ('STPhrases.txt', st_p)):
    for l in open(f"{src}/{fn}", encoding='utf-8'):
        if l.startswith('#') or '\t' not in l: continue
        a, b = l.rstrip('\n').split('\t')
        d[a] = b.split()
def to_trad(w):
    r, i = [], 0
    while i < len(w):
        for n in range(min(len(w) - i, 6), 1, -1):
            if w[i:i+n] in st_p: r.append(st_p[w[i:i+n]][0]); i += n; break
        else:
            r.append(st_c.get(w[i], [w[i]])[0]); i += 1
    return ''.join(r)
trad = collections.defaultdict(list)
for k, v in entries.items():
    for f, w in v:
        trad[k].append((f, to_trad(w)))
        # one simplified character can stand for several traditional ones (发: 發 髮)
        if len(w) == 1:
            for alt in st_c.get(w, [])[1:]: trad[k].append((f - 1, alt))
write('ime-zht.txt', trad)

# Japanese: a low cost is a common word
best = {}
for fn in sorted(glob.glob(f"{src}/dictionary0?.txt")):
    for l in open(fn, encoding='utf-8'):
        p = l.rstrip('\n').split('\t')
        if len(p) < 5: continue
        y, cost, w = p[0], int(p[3]), p[4]
        if not re.fullmatch(r'[ぁ-ゖー]+', y) or len(y) > 10 or len(w) > 12: continue
        if (y, w) not in best or cost < best[(y, w)]: best[(y, w)] = cost
rank = sorted(best.items(), key=lambda x: x[1])[:170000]
ja = collections.defaultdict(list)
for (y, w), cost in rank: ja[y].append((-cost, w))
write('ime-ja.txt', ja)
