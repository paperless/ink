# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a tiny library and exercise the same file paths as ink."""
import io
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile

from PIL import Image

root = Path.cwd()
with tempfile.TemporaryDirectory() as tmp:
    library = Path(tmp)
    home = library / ".kobo-ng"
    home.mkdir()
    (library / "ink").mkdir()
    (library / "ink" / "README.txt").touch()
    (library / "ink-install.log").touch()
    (home / "titles.txt").write_text("Edited||Novel\n")
    (library / "Novel.epub").touch()
    for name in ("Kobo.kepub", "Book.kepub.epub", "Book.EPUB"):
        with zipfile.ZipFile(library / name, "w") as z:
            z.writestr("META-INF/container.xml", '<container><rootfiles><rootfile full-path="main.opf"/></rootfiles></container>')
            z.writestr("main.opf", """<package><metadata><dc:title>Stories</dc:title>
                <dc:publisher>Ink</dc:publisher><dc:language>en</dc:language>
                <dc:description>&lt;p&gt;A short &amp;amp; &lt;i&gt;quiet&lt;/i&gt;&lt;/p&gt;&lt;p&gt;story&lt;/p&gt;</dc:description></metadata>
                <manifest><item id="a" href="a.xhtml"/><item id="b" href="b.xhtml"/></manifest>
                <spine><itemref idref="a"/><itemref idref="b"/></spine></package>""")
            z.writestr("a.xhtml", '<p>A <i>quiet</i> <b>story</b> <a href="b.xhtml#fn">note</a></p>')
            z.writestr("b.xhtml", '<aside id="fn">The source.</aside>')
    (library / "Plain.txt").write_bytes(b"\xef\xbb\xbfHello\r\nWorld")
    (library / "Plain.md").write_text("# Heading\nA **bold** and *slanted* line.")
    (library / "a.markdown").touch()
    images = [Image.new("RGB", (90, 140), c) for c in ("red", "blue")]
    images[0].save(library / "Small.png")
    images[0].save(library / "Two.pdf", save_all=True, append_images=images[1:])
    with zipfile.ZipFile(library / "Two.cbz", "w") as z:
        for i in [1, 0]:
            data = io.BytesIO()
            images[i].save(data, "PNG")
            z.writestr(f"pages/{i}.png", data.getvalue())
    for i in range(520):
        (library / f"Book {i}.txt").touch()
    for _ in range(2):
        subprocess.run(["sh", "tools/scan.sh", str(home), tmp], check=True)
        lines = (home / "titles.txt").read_text().splitlines()
        assert len(lines) == 529, len(lines)
        assert "Edited||Novel.epub" in lines and "Stories||Kobo.kepub" in lines
        assert not any("README" in line for line in lines)
    (library / "Cache.txt").write_text("first")
    subprocess.run([root / ".zig-cache/host/hosttest"], check=True, cwd=root / "gen",
                   env=dict(os.environ, INK_SCRIPT_FONTS="fonts/script", INK_FIXTURES=tmp))

# Exercise the real staging script using only a temporary mount and a dummy package.
with tempfile.TemporaryDirectory() as tmp:
    stage = Path(tmp)
    package = stage / "zig-out" / "KoboRoot.tgz"
    package.parent.mkdir()
    package.write_bytes(b"test package")
    volume = stage / "reader"
    kobo = volume / ".kobo"
    kobo.mkdir(parents=True)
    version = kobo / "version"
    model = "00000000-0000-0000-0000-000000000"
    for record in (None, "393", ",,," + model + "391", ",,," + model + "390",
                   ",,," + model + "393\nextra", ",,," + model + "393\r\n"):
        if record is not None:
            version.write_bytes(record.encode())
        run = subprocess.run(["sh", root / "tools/install.sh", volume], cwd=stage, capture_output=True)
        if record and record.endswith("393\r\n"):
            assert run.returncode == 0
            assert (kobo / package.name).read_bytes() == package.read_bytes()
            assert (kobo / "upgrade").is_dir()
        else:
            assert run.returncode != 0
            assert not (kobo / package.name).exists() and not (kobo / "upgrade").exists()
        assert not (kobo / "KoboRoot.tgz.part").exists()
