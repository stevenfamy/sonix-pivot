#!/usr/bin/env python3
"""Makes the interface and book faces out of free fonts (fonttools 4.60).

    fonts.py IN SELAWIK OUT

IN holds the official NotoSansSC (subset OTF), NotoSans, NotoSansThai,
NotoSansArabic and Literata files (thai.ttf and thai-bold.ttf are NotoSansThai as
it comes), SELAWIK the folder with selawik-regular.ttf and -bold.ttf.

default.otf / bold.otf   Selawik's letters, Noto Sans for the Latin, Greek and
                         Cyrillic Selawik lacks, Noto Sans SC for the rest
arabic[-bold].ttf        Noto Sans Arabic, smaller and higher
light-cjk.otf            Noto Sans SC Light with the common characters only
light-letters.ttf        Noto Sans Light: the Latin, Greek and Cyrillic that
                         Selawik Light lacks, as large as its letters
light-thai.ttf           Noto Sans Thai Light, a little smaller
Literata-*.ttf           with a line as high as the reader's pages are made for
"""
import sys

from fontTools import subset
from fontTools.misc.transform import Transform
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.t2CharStringPen import T2CharStringPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

# The height of a line, which every page is laid out for.
ASCENT, DESCENT = 1044, -282
# Selawik is a small face: at this scale its capitals are as high as Noto's Chinese wants.
SELAWIK, NOTO = 740 / 700, 0.97
# The tails of Arabic end where the line does, or a label would cut their dots off.
ARABIC, ARABIC_UP = 0.94, 114
# As large as Selawik Light; and Thai with room in the line for a tone mark over an upper vowel.
LIGHT, LIGHT_THAI = 0.92, 0.95
OFL = "This Font Software is licensed under the SIL Open Font License, Version 1.1. " \
      "This license is available with a FAQ at: https://openfontlicense.org"


def only(font, letters):
    options = subset.Options(layout_features=[], notdef_outline=True, name_IDs=[], hinting=True,
                             drop_tables=["GSUB", "GPOS", "GDEF", "BASE", "vhea", "vmtx", "VORG", "DSIG", "STAT"])
    tool = subset.Subsetter(options)
    tool.populate(unicodes=letters)
    tool.subset(font)


def line_height(font, ascent, descent):
    font["hhea"].ascent = font["OS/2"].sTypoAscender = font["OS/2"].usWinAscent = ascent
    font["hhea"].descent = font["OS/2"].sTypoDescender = descent
    font["OS/2"].usWinDescent = -descent
    font["hhea"].lineGap = font["OS/2"].sTypoLineGap = 0


def call(font, family, style, owners):
    font["name"].names = []
    name = font["name"]
    for number, text in ((0, owners), (1, family), (2, style), (4, f"{family} {style}"),
                         (6, f"{family}-{style}".replace(" ", "")), (13, OFL), (14, "https://openfontlicense.org")):
        name.setName(text, number, 3, 1, 0x409)


def outline(glyphs, name, pen, transform):
    # Overlapping parts are drawn whole, without references to other glyphs.
    whole = DecomposingRecordingPen(glyphs)
    glyphs[name].draw(whole)
    whole.replay(TransformPen(pen, transform))


def interface(folder, selawik, style):
    font = TTFont(f"{folder}/NotoSansSC-{style}.otf")
    sources = []
    taken = set()
    for path, scale in ((f"{selawik}/selawik-{style.lower()}.ttf", SELAWIK), (f"{folder}/NotoSans-{style}.ttf", NOTO)):
        source = TTFont(path)
        letters = {c: n for c, n in source.getBestCmap().items() if c >= 0x20 and c not in taken}
        if sources:  # of Noto Sans the alphabets; signs come from the Chinese face, drawn to its square
            chinese = set(font.getBestCmap())
            letters = {c: n for c, n in letters.items() if c < 0x530 or 0x1E00 <= c < 0x2000 or c not in chinese}
        taken |= set(letters)
        sources.append((source, letters, scale * 1000 / source["head"].unitsPerEm))
    only(font, set(font.getBestCmap()) - taken)

    top = font["CFF "].cff.topDictIndex[0]
    strings = top.CharStrings
    private = top.FDArray[0].Private
    nominal = getattr(private, "nominalWidthX", 0)
    order, cmap = list(font.getGlyphOrder()), {}
    used = set(order)
    free = (n for n in (f"cid{i:05d}" for i in range(1, 65535)) if n not in used)
    for source, letters, scale in sources:
        glyphs = source.getGlyphSet()
        for letter, name in sorted(letters.items()):
            width = round(glyphs[name].width * scale)
            pen = T2CharStringPen(width - nominal, None)
            outline(glyphs, name, pen, Transform(scale, 0, 0, scale, 0, 0))
            drawn, new = pen.getCharString(private, strings.globalSubrs), next(free)
            strings.charStrings[new] = len(strings.charStringsIndex)
            strings.charStringsIndex.append(drawn)
            top.FDSelect.append(0)
            order.append(new)
            cmap[letter] = new
            font["hmtx"][new] = (width, 0)
    top.charset = order
    top.CIDCount = 65535
    font.setGlyphOrder(order)
    for table in font["cmap"].tables:
        if table.isUnicode() and table.format != 14:
            table.cmap.update({c: n for c, n in cmap.items() if table.format == 12 or c < 0x10000})
    line_height(font, ASCENT, DESCENT)
    call(font, "Sonix Sans", style, "Letters (c) 2015 Microsoft Corporation, with Reserved Font Name Selawik; (c) 2022 The "
         "Noto Project Authors; (c) 2014-2021 Adobe. Modified for Sonix Pivot: put together, rescaled.")
    return font


def rescale(font, scale, up=0):
    glyphs, table = font.getGlyphSet(), {}
    move = Transform(scale, 0, 0, scale, 0, up)
    for name in font.getGlyphOrder():
        pen = TTGlyphPen(None)
        outline(glyphs, name, pen, move)
        table[name] = pen.glyph()
    for name, glyph in table.items():
        font["glyf"][name] = glyph
        glyph.recalcBounds(font["glyf"])
        font["hmtx"][name] = (round(font["hmtx"][name][0] * scale), getattr(glyph, "xMin", 0))
    for hints in ("fpgm", "prep", "cvt ", "gasp"):
        if hints in font:
            del font[hints]


def arabic(folder, style):
    font = TTFont(f"{folder}/NotoSansArabic-{style}.ttf")
    only(font, set(font.getBestCmap()))
    rescale(font, ARABIC, ARABIC_UP)
    line_height(font, ASCENT, DESCENT)
    call(font, "Sonix Arabic", style, "Copyright 2022 The Noto Project Authors (https://github.com/notofonts/arabic). "
         "Modified for Sonix Pivot: rescaled, raised.")
    return font


def common():
    """The characters of everyday Chinese, simplified and traditional, and Japanese: what the
    national standards put first, and what Cantonese is written with besides."""
    def table(codec, rows, cells):
        for row in rows:
            for cell in cells:
                try:
                    yield ord(bytes((row, cell)).decode(codec))
                except (UnicodeDecodeError, TypeError):
                    pass
    letters = set(table("gb2312", range(0xA1, 0xF8), range(0xA1, 0xFF)))
    letters |= set(table("big5", range(0xA1, 0xC7), range(0x40, 0xFF)))
    letters |= set(table("euc_jp", range(0xA1, 0xD0), range(0xA1, 0xFF)))
    return letters | {ord(c) for c in "嘅咗喺嘢冇唔佢哋啲嗰嚟咁噉咩乜嘥攞揸瞓掟諗嬲孭冚曱甴嗌嚿啱嘞喎嗱囉噃咪掂搵揾睇畀俾攰嘔嗮晒嚇"}


def light(folder, out):
    font = TTFont(f"{folder}/NotoSansSC-Light.otf")
    only(font, {c for c in common() & set(font.getBestCmap()) if c >= 0x2E80})
    line_height(font, ASCENT, DESCENT)
    call(font, "Sonix CJK", "Light", "(c) 2014-2021 Adobe. Modified for Sonix Pivot: common characters only.")
    font.save(f"{out}/light-cjk.otf")

    font = TTFont(f"{folder}/NotoSans-Light.ttf")
    only(font, {c for c in font.getBestCmap() if 0xA0 <= c < 0x530 or 0x1E00 <= c < 0x2000})
    rescale(font, LIGHT)
    line_height(font, ASCENT, DESCENT)
    call(font, "Sonix Letters", "Light", "Copyright 2022 The Noto Project Authors "
         "(https://github.com/notofonts/latin-greek-cyrillic). Modified for Sonix Pivot: rescaled.")
    font.save(f"{out}/light-letters.ttf")

    font = TTFont(f"{folder}/NotoSansThai-Light.ttf")
    ascent, descent = font["hhea"].ascent, font["hhea"].descent
    only(font, set(font.getBestCmap()))
    rescale(font, LIGHT_THAI)
    line_height(font, round(ascent * LIGHT_THAI), round(descent * LIGHT_THAI))
    call(font, "Sonix Thai", "Light", "Copyright 2022 The Noto Project Authors (https://github.com/notofonts/thai). "
         "Modified for Sonix Pivot: rescaled.")
    font.save(f"{out}/light-thai.ttf")


def main(folder, selawik, out):
    light(folder, out)
    for style, ours, end in (("Regular", "default", ""), ("Bold", "bold", "-bold")):
        interface(folder, selawik, style).save(f"{out}/{ours}.otf")
        arabic(folder, style).save(f"{out}/arabic{end}.ttf")
    for style in ("Regular", "Italic", "Bold", "BoldItalic"):
        font = TTFont(f"{folder}/Literata-{style}.ttf")
        line_height(font, 1057, -261)
        font.save(f"{out}/Literata-{style}.ttf")


if __name__ == "__main__":
    main(*sys.argv[1:])
