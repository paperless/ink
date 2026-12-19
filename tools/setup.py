#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Everything the build needs that isn't this repository's own, into gen/. Run by zig build.

  gen/fonts      fonts for the device, and the data it reads at run time (hyphenation, input methods)
  gen/include    headers baked from those: glyph atlases, icons, keyboards, licences, logos
  gen/licenses   texts the About screen shows
  gen/src        what those are generated from, kept so they can be regenerated

Arguments are name=path, from build.zig: the packages in build.zig.zon, plus zig=<the compiler>.
Files that no package can supply are in tools/assets.txt, with their checksums.
"""
import glob, hashlib, os, shutil, subprocess, sys, tarfile, urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
PY = sys.executable
os.environ.setdefault("SOURCE_DATE_EPOCH", "1700000000")   # fontTools stamps fonts with the time otherwise
args = dict(a.split("=", 1) for a in sys.argv[1:])
ZIG = args.pop("zig")
DEP = args

def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""): h.update(block)
    return h.hexdigest()

def run(*cmd, **kw):
    print("  ", " ".join(str(c) for c in cmd)[:110], flush=True)
    subprocess.run([str(c) for c in cmd], check=True, **kw)

def stamp():
    """Skip all of this when the tools and pins haven't changed."""
    h = hashlib.sha256()
    for p in sorted(glob.glob("tools/*.py") + glob.glob("tools/*.txt") + glob.glob("assets/*") + ["build.zig.zon"]):
        h.update(p.encode()); h.update(open(p, "rb").read())
    return h.hexdigest()

def need_tools():
    try:
        import PIL, fontTools  # noqa: F401
    except ImportError as e:
        sys.exit(f"{e.name} is missing. Install the Python tools first: pip install -r tools/requirements.txt")

def assets():
    for line in open("tools/assets.txt"):
        want, dest, url = line.split()
        dest = f"gen/{dest}"
        if os.path.exists(dest) and sha(dest) == want: continue
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        print("   download", dest, flush=True)
        data = urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "ink-build"}), timeout=600).read()
        if hashlib.sha256(data).hexdigest() != want:
            sys.exit(f"{url}: the checksum doesn't match tools/assets.txt")
        open(dest, "wb").write(data)

def cp(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(src, dst)

def mbedtls():
    if os.path.exists("gen/mbedtls/.done"): return
    shutil.rmtree("gen/mbedtls", ignore_errors=True)
    os.makedirs("gen/mbedtls")
    with tarfile.open("gen/src/mbedtls.tar.bz2", "r:bz2") as t:
        for m in t.getmembers():
            p = m.name.split("/", 1)[1] if "/" in m.name else ""
            if m.isfile() and (p.startswith("library/") or p.startswith("include/") or p == "LICENSE"):
                dest = "gen/mbedtls/" + p
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                with t.extractfile(m) as f, open(dest, "wb") as o: o.write(f.read())
    open("gen/mbedtls/.done", "w").close()

def from_packages():
    for w in ("Regular", "Medium", "SemiBold"):
        cp(f"{DEP['inter']}/extras/ttf/Inter-{w}.ttf", f"gen/fonts/Inter-{w}.ttf")
    cp(f"{DEP['inter']}/LICENSE.txt", "gen/fonts/Inter-LICENSE.txt")
    # interface text the atlases don't hold, such as Cyrillic and Vietnamese
    cp(f"{DEP['inter']}/extras/ttf/Inter-Medium.ttf", "gen/fonts/script/Inter-Medium.ttf")
    cp(f"{DEP['font_awesome']}/webfonts/fa-solid-900.ttf", "gen/fonts/fa-solid-900.ttf")
    cp(f"{DEP['freefont']}/FreeSerif.ttf", "gen/fonts/FreeSerif.ttf")
    cp("tools/LICENSES-ime.txt", "gen/fonts/script/LICENSES-ime.txt")

def wordnet():
    entries = {}
    with tarfile.open("gen/src/wordnet.tar.gz", "r:gz") as t:
        with open("gen/licenses/WordNet.txt", "wb") as out:
            out.write(t.extractfile("WordNet-3.0/LICENSE").read())
        for part in ("noun", "verb", "adj", "adv"):
            data = t.extractfile("WordNet-3.0/dict/data." + part).read()
            for row in t.extractfile("WordNet-3.0/dict/index." + part):
                if row.startswith(b" "): continue
                fields = row.split()
                word = fields[0].replace(b"_", b" ")
                at = int(fields[6 + int(fields[3])])
                gloss = data[at:data.index(b"\n", at)].split(b"|", 1)[1].strip()
                entries.setdefault(word, part.encode() + b". " + gloss)
    with open("gen/english.tsv", "wb") as out:
        for word, gloss in sorted(entries.items()):
            out.write(word + b"\t" + gloss + b"\n")

def derived():
    wordnet()
    run(PY, "-m", "fontTools.varLib.instancer", "gen/fonts/Literata-VF.ttf", "wght=440", "opsz=12", "-o", "gen/fonts/script/Literata-Text.ttf", "-q")
    run(PY, "-I", "tools/mkhyph.py", DEP["tex_hyphen"], "gen/fonts/script", "gen/src/ro")
    ime = "gen/src/ime"
    cp(f"{DEP['jieba']}/jieba/dict.txt", f"{ime}/dict.txt")
    cp(f"{DEP['pinyin_data']}/pinyin.txt", f"{ime}/pinyin.txt")
    cp(f"{DEP['phrase_pinyin_data']}/large_pinyin.txt", f"{ime}/large_pinyin.txt")
    for f in ("STCharacters", "STPhrases"):
        cp(f"{DEP['opencc']}/data/dictionary/{f}.txt", f"{ime}/{f}.txt")
    run(PY, "-I", "tools/mkime.py", ime, "gen/fonts/script")

def headers():
    inc = "gen/include"
    os.makedirs(inc, exist_ok=True)
    f = "gen/fonts"
    run(PY, "-I", "tools/fontgen.py", "translate", f"{inc}/font_translate.h")
    for px in (34, 38, 42, 48, 54, 60):      # reading faces: Literata, its sturdy text size, darkened a little for e-ink
        run(PY, "-I", "tools/fontgen.py", "face", f"{f}/Literata-VF.ttf", px, f"{inc}/font_b{px}.h", f"b{px}", 440, 12, 0.82)
    run(PY, "-I", "tools/fontgen.py", "face", f"{f}/Literata-VF.ttf", 88, f"{inc}/font_display.h", "display", 520, 72, 0.95)
    run(PY, "-I", "tools/fontgen.py", "face", f"{f}/Literata-VF.ttf", 50, f"{inc}/font_title.h", "title", 560, 36, 0.9)
    run(PY, "-I", "tools/fontgen.py", "face", f"{f}/Inter-Medium.ttf", 36, f"{inc}/font_ui.h", "ui", "-", "-", 0.9)
    run(PY, "-I", "tools/fontgen.py", "face", f"{f}/Inter-Regular.ttf", 29, f"{inc}/font_small.h", "small", "-", "-", 0.85)
    run(PY, "-I", "tools/fontgen.py", "face", f"{f}/Inter-SemiBold.ttf", 38, f"{inc}/font_strong.h", "strong", "-", "-", 0.9)
    run(PY, "-I", "tools/icongen.py", f"{f}/fa-solid-900.ttf", 64, f"{inc}/ico_atlas.h")
    with open(f"{inc}/kb_tables.h", "w") as o: run(PY, "-I", "tools/mkkb.py", stdout=o)
    with open(f"{inc}/logos.h", "w") as o: run(PY, "-I", "tools/logogen.py", "gen/src/logos", stdout=o)
    art = open("assets/off.jpg", "rb").read()
    with open(f"{inc}/off_art.h", "w") as o:
        o.write("/* assets/off.jpg: what stays on the screen while the Kobo is off. */\nstatic const unsigned char OFF_ART[] = {\n")
        for i in range(0, len(art), 32): o.write(",".join(map(str, art[i:i + 32])) + ",\n")
        o.write("};\n")
    out = subprocess.run([ZIG, "env"], capture_output=True, text=True).stdout
    lib = next(l.split('"')[1] for l in out.splitlines() if "lib_dir" in l)
    zig_license = next(p for p in (f"{lib}/LICENSE", f"{lib}/../LICENSE", f"{lib}/../../LICENSE", os.path.dirname(os.path.realpath(ZIG)) + "/../LICENSE") if os.path.exists(p))
    with open(f"{inc}/licenses_data.h", "w") as o:
        run(PY, "-I", "tools/mklicenses.py", f"musl={lib}/libc/musl/COPYRIGHT", f"zig_license={zig_license}", *[f"{k}={v}" for k, v in DEP.items()], stdout=o)

def main():
    done = "gen/.setup-done"
    s = stamp()
    if os.path.exists(done) and open(done).read() == s and os.path.exists("gen/mupdf/.source") and os.path.exists("gen/english.tsv"):
        return
    need_tools()
    assets()
    archive = "gen/src/mupdf.tar.gz"
    stampfile = "gen/mupdf/.source"
    digest = sha(archive)
    if not os.path.exists(stampfile) or open(stampfile).read() != digest:
        shutil.rmtree("gen/mupdf", ignore_errors=True)
        with tarfile.open(archive, "r:gz") as t:
            for m in t:
                if not m.isfile(): continue
                rel = m.name.partition("/")[2]
                if not rel or rel.startswith("/") or ".." in rel.split("/"): sys.exit("Unexpected MuPDF path")
                dest = "gen/mupdf/" + rel
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                with t.extractfile(m) as f, open(dest, "wb") as o: shutil.copyfileobj(f, o)
                os.utime(dest, (m.mtime, m.mtime))
        open(stampfile, "w").write(digest)
    mbedtls()
    from_packages()
    derived()
    headers()
    open(done, "w").write(s)
    print("setup done", flush=True)

main()
