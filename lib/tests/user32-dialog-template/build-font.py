"""Reproduce the authored layout font. Only generation requires fontTools."""
from pathlib import Path
from string import ascii_letters

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

builder = FontBuilder(1000, isTTF=True)
builder.setupGlyphOrder([".notdef", "letter"])
builder.setupCharacterMap({ord(ch): "letter" for ch in ascii_letters})
empty = TTGlyphPen(None).glyph()
letter = TTGlyphPen(None)
letter.moveTo((80, 0))
letter.lineTo((520, 0))
letter.lineTo((520, 700))
letter.lineTo((80, 700))
letter.closePath()
builder.setupGlyf({".notdef": empty, "letter": letter.glyph()})
builder.setupHorizontalMetrics({".notdef": (600, 0), "letter": (600, 80)})
builder.setupHorizontalHeader(ascent=800, descent=-200)
builder.setupNameTable({
    "familyName": "Execute Layout Fixture",
    "styleName": "Regular",
    "uniqueFontIdentifier": "Execute Layout Fixture Regular",
    "fullName": "Execute Layout Fixture Regular",
    "psName": "ExecuteLayoutFixture-Regular",
})
builder.setupOS2(sTypoAscender=800, sTypoDescender=-200, usWinAscent=800,
                 usWinDescent=200, ulCodePageRange1=1, ulUnicodeRange1=1)
builder.setupPost()
builder.setupMaxp()
builder.font["head"].created = builder.font["head"].modified = 2082844800
builder.font.recalcTimestamp = False
builder.save(Path(__file__).with_name("layout.ttf"))
