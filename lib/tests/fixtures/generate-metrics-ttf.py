"""Regenerate Execute Korean Metrics.ttf with fontTools (test-only original face)."""
from pathlib import Path
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

glyphs = [".notdef", "space", "A", "i", "han", "geul", "supplementary"]
face = FontBuilder(1000, isTTF=True)
face.setupGlyphOrder(glyphs)
face.setupCharacterMap({32: "space", 65: "A", 66: "geul", 67: "i", 105: "i", 0xD55C: "han", 0xAE00: "geul", 0x1F600: "supplementary"})
# Purpose-built geometric shapes, not extracted from any installed font.
boxes = {
    ".notdef": [(20, 0, 340, 650)],
    "space": [],
    "A": [],  # Two deliberately curved contours below.
    "i": [(20, 0, 120, 530), (20, 620, 120, 720)],
    "han": [(20, 510, 350, 680), (420, 330, 490, 730), (20, 0, 490, 70)],
    "supplementary": [(20, 0, 400, 620)],
    "geul": [(20, 550, 550, 730), (20, 420, 550, 490), (20, 0, 550, 270)],
}
outlines = {}
for name, rectangles in boxes.items():
    pen = TTGlyphPen(None)
    for x0, y0, x1, y1 in rectangles:
        pen.moveTo((x0, y0))
        for p in [(x0, y1), (x1, y1), (x1, y0)]:
            pen.lineTo(p)
        pen.closePath()
    if name == "A":
        pen.moveTo((40, 360))
        pen.qCurveTo((40, 720), (280, 720))
        pen.qCurveTo((520, 720), (520, 360))
        pen.qCurveTo((520, 0), (280, 0))
        pen.qCurveTo((40, 0), (40, 360))
        pen.closePath()
        # Opposite winding leaves a real hole in the outer curved shape.
        pen.moveTo((160, 360))
        pen.qCurveTo((160, 150), (280, 150))
        pen.qCurveTo((400, 150), (400, 360))
        pen.qCurveTo((400, 570), (280, 570))
        pen.qCurveTo((160, 570), (160, 360))
        pen.closePath()
    outlines[name] = pen.glyph()
face.setupGlyf(outlines)
face.setupHorizontalMetrics(dict(zip(glyphs, [(400, 20), (250, 0), (540, 20),
                                              (180, 20), (600, 20), (650, 20), (440, 20)])))
face.setupHorizontalHeader(ascent=800, descent=-200, lineGap=150)
face.setupNameTable({"familyName": "테스트 Sans", "styleName": "Regular",
                     "uniqueFontIdentifier": "Execute Korean Metrics 1.0",
                     "fullName": "테스트 Sans Regular", "psName": "ExecuteMetrics-Regular"})
face.setupOS2(sTypoAscender=800, sTypoDescender=-200, sTypoLineGap=150,
              usWinAscent=900, usWinDescent=250, usWeightClass=400,
              ulCodePageRange1=(1 << 0) | (1 << 19))
face.font["OS/2"].panose.bFamilyType = 2
face.font["OS/2"].panose.bSerifStyle = 11
face.font["OS/2"].panose.bProportion = 3
face.setupPost()
face.font.recalcTimestamp = False
face.font["head"].created = face.font["head"].modified = 3800000000
face.save(Path(__file__).with_name("execute-metrics.ttf"))
