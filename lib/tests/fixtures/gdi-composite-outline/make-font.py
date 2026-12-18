"""Generate a geometric, source-authored TrueType test font (no system fonts)."""
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib.tables.ttProgram import Program


def rects(*rectangles):
    pen = TTGlyphPen(None)
    for x0, y0, x1, y1 in rectangles:
        pen.moveTo((x0, y0))
        for point in ((x0, y1), (x1, y1), (x1, y0)):
            pen.lineTo(point)
        pen.closePath()
    return pen.glyph()


outlines = {
    ".notdef": rects(),
    "body": rects((64, 0, 384, 384)),
    "mark": rects((0, 0, 96, 96)),
    "flat": rects((96, -32, 416, 352), (-64, 512, 32, 608)),
}

pen = TTGlyphPen(outlines)
pen.addComponent("body", (1, 0, 0, 1, 32, -32))
pen.addComponent("mark", (1, 0, 0, 1, -64, 512))
translated = pen.glyph()
# TTGlyphPen defaults to grid rounding. This fixture wants design-unit
# offsets; the two components exercise byte and word arguments respectively.
translated.components[0].flags = 0x1200  # unscaled offset and USE_MY_METRICS
translated.components[1].flags = 0x1000
translated.program = Program()
translated.program.fromBytecode([0x00])  # SVTCA[y], skipped by the unhinted driver
outlines["translated"] = translated

pen = TTGlyphPen(outlines)
pen.addComponent("body", (0.5, 0, 0, 0.5, 0, 0))
transformed = pen.glyph()
transformed.components[0].flags = 0
outlines["transformed"] = transformed  # Legitimate font, unsupported mode.

face = FontBuilder(1024,isTTF=True)
face.setupGlyphOrder(list(outlines))
face.setupCharacterMap({65:"body",67:"translated",68:"flat",69:"transformed"})
face.setupGlyf(outlines)
face.setupHorizontalMetrics({name:(800 if name=="translated" else 640,glyph.xMin if glyph.numberOfContours else 0)
                             for name,glyph in outlines.items()})
face.setupHorizontalHeader(ascent=768,descent=-256)
face.setupNameTable({"familyName":"Execute Composite Fixture","styleName":"Regular",
                     "uniqueFontIdentifier":"Execute Composite Fixture 1",
                     "fullName":"Execute Composite Fixture Regular",
                     "psName":"ExecuteCompositeFixture-Regular"})
face.setupOS2(sTypoAscender=768,sTypoDescender=-256,usWinAscent=768,usWinDescent=256,
              ulCodePageRange1=1)
face.setupPost()
face.font.recalcTimestamp=False
face.font["head"].created=face.font["head"].modified=3800000000
face.save(Path(__file__).with_name("fixture.ttf"))
