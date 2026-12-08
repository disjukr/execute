"""Create a source-authored test-only quadratic/compound face from our metrics face."""
from pathlib import Path
from fontTools.ttLib import TTFont
from fontTools.pens.ttGlyphPen import TTGlyphPen

here = Path(__file__).parent
face = TTFont(here / "execute-metrics.ttf", recalcTimestamp=False)
glyphs = face["glyf"]
pen = TTGlyphPen(None)
# Convex quadratic oval with an opposite-wound interior; both start on-curve.
for start, curves in [
    ((40, 360), [((40, 720), (280, 720)), ((520, 720), (520, 360)),
                ((520, 0), (280, 0)), ((40, 0), (40, 360))]),
    ((160, 360), [((160, 150), (280, 150)), ((400, 150), (400, 360)),
                 ((400, 570), (280, 570)), ((160, 570), (160, 360))]),
]:
    pen.moveTo(start)
    for control, end in curves:
        pen.qCurveTo(control, end)
    pen.closePath()
glyphs["A"] = pen.glyph()
face["hmtx"]["A"] = (540, 40)
# Existing han is a real straight-line simple glyph.
compound = TTGlyphPen(glyphs)
compound.addComponent("A", (1, 0, 0, 1, 0, 0))
glyphs["supplementary"] = compound.glyph()
face.save(here / "execute-quadratic-outline.ttf")
