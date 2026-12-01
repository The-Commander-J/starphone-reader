"""Builds the sample books in test/data that the tests read (and that you can copy into the game to try the app).

    py -I tools/make_samples.py test/data

- Kurzgeschichte.epub: EPUB 3 with a nav document, a cover image (properties="cover-image"), umlauts, entities,
  a scene break, a list and a link target inside a chapter.
- Logbuch.epub: EPUB 2 with an NCX table of contents, <meta name="cover">, and a long paragraph.
- Kapitel-Test.txt: Windows-1252 text with "Kapitel" headings and hard-wrapped paragraphs.
- Gutenberg-Probe.txt: UTF-8 text in the Project Gutenberg frame (Title: / Author: / *** START OF ...).
- Gutenberg-Probe.png: a picture next to the TXT file, used as its cover.
"""

import io
import sys
import zipfile
from pathlib import Path

try:
    from PIL import Image, ImageDraw
except ImportError:  # the covers are optional
    Image = None


def cover(color, size=(600, 900), fmt="JPEG"):
    if Image is None:
        return b""
    img = Image.new("RGB", size, color)
    d = ImageDraw.Draw(img)
    d.rectangle([40, 300, size[0] - 40, 420], fill=(240, 240, 240))
    buf = io.BytesIO()
    img.save(buf, fmt)
    return buf.getvalue()


def write_epub(path, files, opf_path="OEBPS/content.opf"):
    with zipfile.ZipFile(path, "w") as z:
        # mimetype first and stored, as the EPUB specification asks
        z.writestr(zipfile.ZipInfo("mimetype"), "application/epub+zip", compress_type=zipfile.ZIP_STORED)
        z.writestr("META-INF/container.xml",
                   '<?xml version="1.0"?>\n<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">'
                   f'<rootfiles><rootfile full-path="{opf_path}" media-type="application/oebps-package+xml"/></rootfiles></container>',
                   compress_type=zipfile.ZIP_DEFLATED)
        for name, data in files.items():
            z.writestr(name, data, compress_type=zipfile.ZIP_DEFLATED)


XHTML = """<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops">
<head><title>{title}</title><style>p {{ text-indent: 1em; }}</style></head>
<body>
{body}
</body>
</html>"""


def kurzgeschichte(out):
    ch1 = XHTML.format(title="Erstes Kapitel", body="""
<h1 id="k1">Erstes Kapitel: Ankunft auf Jemison</h1>
<p>Die <i>Frontier</i> setzte sanft auf. &#8222;Willkommen in New Atlantis&#8220;, sagte Vasco &amp; lachte.</p>
<p>Über der Stadt hingen Wolken, grün&shy;lich im Licht der Sonne. Größe, Übermut, Ärger &ndash; alles da.</p>
<p>* * *</p>
<p>Später am Abend:<br/>Eine zweite Zeile nach einem Zeilenumbruch.</p>
<ul><li>Erster Punkt</li><li>Zweiter Punkt</li></ul>
<script>alert('nie sichtbar');</script>
""")
    ch2 = XHTML.format(title="Zweites Kapitel", body="""
<section>
<h2>Zweites Kapitel: Die Lodge</h2>
<p>Die Lodge war leer. Nur Barrett saß am Fenster.</p>
<p id="mitte">Hier beginnt die Mitte des Kapitels, auf die das Inhaltsverzeichnis zeigt.</p>
<p>Das Ende der Geschichte &hellip; vorerst.</p>
</section>
""")
    nav = XHTML.format(title="Inhalt", body="""
<nav epub:type="toc"><h1>Inhalt</h1><ol>
<li><a href="text/kapitel1.xhtml">Ankunft auf Jemison</a></li>
<li><a href="text/kapitel2.xhtml">Die Lodge</a>
  <ol><li><a href="text/kapitel2.xhtml#mitte">Die Mitte</a></li></ol></li>
</ol></nav>
<nav epub:type="landmarks"><ol><li><a href="text/kapitel1.xhtml">Start</a></li></ol></nav>
""")
    cover_page = XHTML.format(title="Cover", body='<div><img src="../images/titel.jpg" alt="Cover"/></div>')
    opf = """<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id">
<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
<dc:identifier id="id">urn:uuid:12345678-1234-1234-1234-123456789abc</dc:identifier>
<dc:title>Ankunft &amp; Abschied</dc:title>
<dc:creator>Jörg Müller</dc:creator>
<dc:language>de</dc:language>
</metadata>
<manifest>
<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
<item id="cover-page" href="text/cover.xhtml" media-type="application/xhtml+xml"/>
<item id="c1" href="text/kapitel1.xhtml" media-type="application/xhtml+xml"/>
<item id="c2" href="text/kapitel2.xhtml" media-type="application/xhtml+xml"/>
<item id="img" href="images/titel.jpg" media-type="image/jpeg" properties="cover-image"/>
</manifest>
<spine><itemref idref="cover-page"/><itemref idref="c1"/><itemref idref="c2"/></spine>
</package>"""
    files = {
        "OEBPS/content.opf": opf,
        "OEBPS/nav.xhtml": nav,
        "OEBPS/text/cover.xhtml": cover_page,
        "OEBPS/text/kapitel1.xhtml": ch1,
        "OEBPS/text/kapitel2.xhtml": ch2,
    }
    img = cover((40, 70, 120))
    if img:
        files["OEBPS/images/titel.jpg"] = img
    write_epub(out / "Kurzgeschichte.epub", files)


def logbuch(out):
    long_para = " ".join(f"Eintrag {i}: Die Sensoren melden nichts Ungewöhnliches, der Kurs bleibt stabil." for i in range(1, 60))
    pages = {}
    for i in range(1, 4):
        body = f'<h1>Tag {i}</h1>\n' + "\n".join(f"<p>Absatz {j} von Tag {i}. Das Schiff gleitet durch das All, und die Crew schläft.</p>" for j in range(1, 25))
        if i == 2:
            body += f"\n<p>{long_para}</p>"
        pages[f"tag{i}.html"] = XHTML.format(title=f"Tag {i}", body=body)
    ncx = """<?xml version="1.0" encoding="UTF-8"?>
<ncx xmlns="http://www.daisy.org/z3986/2005/ncx/" version="2005-1"><head/><docTitle><text>Logbuch</text></docTitle>
<navMap>
<navPoint id="n1" playOrder="1"><navLabel><text>Tag 1</text></navLabel><content src="tag1.html"/></navPoint>
<navPoint id="n2" playOrder="2"><navLabel><text>Tag 2</text></navLabel><content src="tag2.html"/>
  <navPoint id="n2a" playOrder="3"><navLabel><text>Tag 2, Nachtrag</text></navLabel><content src="tag2.html#nicht-da"/></navPoint>
</navPoint>
<navPoint id="n3" playOrder="4"><navLabel><text>Tag 3</text></navLabel><content src="tag3.html"/></navPoint>
</navMap></ncx>"""
    opf = """<?xml version="1.0" encoding="UTF-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="2.0" unique-identifier="bookid">
<metadata xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:opf="http://www.idpf.org/2007/opf">
<dc:title>Logbuch der Frontier</dc:title>
<dc:creator opf:role="aut">Sarah Morgan</dc:creator>
<meta name="cover" content="cover-img"/>
</metadata>
<manifest>
<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>
<item id="t1" href="tag1.html" media-type="application/xhtml+xml"/>
<item id="t2" href="tag2.html" media-type="application/xhtml+xml"/>
<item id="t3" href="tag3.html" media-type="application/xhtml+xml"/>
<item id="cover-img" href="umschlag.png" media-type="image/png"/>
</manifest>
<spine toc="ncx"><itemref idref="t1"/><itemref idref="t2"/><itemref idref="t3"/></spine>
</package>"""
    files = {"content.opf": opf, "toc.ncx": ncx, **pages}
    img = cover((120, 50, 40), fmt="PNG")
    if img:
        files["umschlag.png"] = img
    write_epub(out / "Logbuch.epub", files, opf_path="content.opf")


def kapitel_txt(out):
    text = []
    for k in range(1, 4):
        text.append(f"Kapitel {k}\n")
        for j in range(1, 6):
            text.append(f"Dies ist ein Absatz im Kapitel {k}, Nummer {j}. Er ist hart umbrochen,\n"
                        f"so wie viele alte Textdateien, und enthält Umlaute: Äpfel, Öfen, Übel, Straße.\n")
    (out / "Kapitel-Test.txt").write_bytes("\r\n".join(text).replace("\n", "\r\n").encode("cp1252"))


def gutenberg_txt(out):
    body = "\n\n".join(f"Paragraph {i} of the probe. It has a few sentences. They wrap\nacross lines like a Gutenberg text."
                       for i in range(1, 30))
    text = ("The Project Gutenberg eBook of A Probe\n\nTitle: A Probe Into Space\nAuthor: Ada Example\n\n"
            "*** START OF THE PROJECT GUTENBERG EBOOK A PROBE ***\n\nCHAPTER I\n\n" + body +
            "\n\nCHAPTER II\n\n" + body + "\n\n*** END OF THE PROJECT GUTENBERG EBOOK A PROBE ***\nLicense text that is not shown.\n")
    (out / "Gutenberg-Probe.txt").write_text(text, encoding="utf-8")
    img = cover((30, 110, 60), fmt="PNG")
    if img:
        (out / "Gutenberg-Probe.png").write_bytes(img)


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "test/data")
    out.mkdir(parents=True, exist_ok=True)
    kurzgeschichte(out)
    logbuch(out)
    kapitel_txt(out)
    gutenberg_txt(out)
    print("samples written to", out)


if __name__ == "__main__":
    main()
