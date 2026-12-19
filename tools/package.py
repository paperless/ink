#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""package.py <ink> <inkeling> <ink-pages> <out KoboRoot.tgz>: the update file for a stock Kobo. Run by zig build package.

Everything goes into /usr/local/ink, where the patched rcS finds it; kobo-first-run.sh does the patching."""
import glob, gzip, io, os, sys, tarfile
ink, inkeling, pages, out = sys.argv[1:5]
os.makedirs(os.path.dirname(out), exist_ok=True)
SCRIPTS = "scan wifi-up wifi-down boot-trace boot-patch boot-restore ink-rescue ink-usb ink-plug factory-reset remove-kobo".split()
files = [(pages, "usr/local/ink/bin/ink-pages"), (ink, "usr/local/ink/bin/ink"), (inkeling, "usr/local/ink/bin/inkeling"),
         ("gen/english.tsv", "usr/local/ink/bin/english.tsv"),
         ("gen/ca-bundle.pem", "usr/local/ink/bin/ca-bundle.pem"),
         ("tools/kobo-first-run.sh", "etc/init.d/upgrade-wifi.sh"),
         ("gen/fonts/Inter-Regular.ttf", "usr/local/ink/fonts/Inter.ttf"), ("gen/fonts/Inter-LICENSE.txt", "usr/local/ink/fonts/Inter-LICENSE.txt"),
         ("gen/fonts/FreeSerif.ttf", "usr/local/ink/fonts/FreeSerif.ttf")]
files += [(f"tools/{s}.sh", f"usr/local/ink/bin/{s}.sh") for s in SCRIPTS]
files += [("tools/90-ink.rules", "usr/local/ink/bin/90-ink.rules")]
files += [(p, "usr/local/ink/script-fonts/" + os.path.basename(p)) for p in sorted(glob.glob("gen/fonts/script/*"))]
EXEC = ("bin/", "upgrade-wifi.sh")     # /etc and /usr already exist: no entries, so tar leaves them alone
dirs = ["usr/local/ink/", "usr/local/ink/bin/", "usr/local/ink/fonts/", "usr/local/ink/script-fonts/"]
def info(name, size=0, isdir=False):
    t = tarfile.TarInfo(name.rstrip("/"))
    t.size = size; t.mtime = 1700000000; t.uid = t.gid = 0; t.uname = t.gname = "root"
    t.type = tarfile.DIRTYPE if isdir else tarfile.REGTYPE
    t.mode = 0o755 if isdir or any(e in name for e in EXEC) else 0o644
    return t
buf = io.BytesIO()
with gzip.GzipFile(fileobj=buf, mode="wb", mtime=0, compresslevel=9, filename="") as gz, tarfile.open(fileobj=gz, mode="w", format=tarfile.USTAR_FORMAT) as tar:
    for d in dirs: tar.addfile(info(d, isdir=True))
    for src, name in files:
        with open(src, "rb") as f: tar.addfile(info(name, os.path.getsize(src)), f)
open(out, "wb").write(buf.getvalue())
print(f"{out}: {len(buf.getvalue()) / 1e6:.0f} MB, {len(files)} files")
