#!/usr/bin/env python3
"""Writes the EPUB that tests/ebook-test.c reads."""
import struct
import sys
import zipfile

out = sys.argv[1]
page = '<html xmlns="http://www.w3.org/1999/xhtml"><head>%s</head><body>%s</body></html>'
words = " ".join("w%d&amp;é" % i for i in range(3000))
files = {
    "META-INF/container.xml": '<container><rootfiles><rootfile full-path="b.opf"/></rootfiles></container>',
    "b.opf": '<package><metadata><dc:title>Test</dc:title></metadata><manifest>'
    + "".join('<item id="c%d" href="c%d.xhtml" media-type="application/xhtml+xml"/>' % (i, i) for i in range(3))
    + "</manifest><spine>" + "".join('<itemref idref="c%d"/>' % i for i in range(3)) + "</spine></package>",
    "c0.xhtml": page % ("", "<p>" + words + "</p>"),
    "c1.xhtml": page % ('<link rel="stylesheet" href="s.css"/>' * 40, '<p class="b">bold</p>'),
    "c2.xhtml": page % ("", "<p>short</p>"),
    "s.css": ".b { font-weight: bold }" + " " * 400000,
}
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for name, text in files.items():
        z.writestr(name, text)

# The last chapter claims to be longer than it is.
data = bytearray(open(out, "rb").read())
at = data.rindex(b"c2.xhtml") - 46
assert data[at : at + 4] == b"PK\1\2"
struct.pack_into("<I", data, at + 24, struct.unpack_from("<I", data, at + 24)[0] + 100)
open(out, "wb").write(data)
