"""Regenerate the fixture's two distinct source-authored authorized faces."""
from pathlib import Path
from fontTools.ttLib import TTFont

here = Path(__file__).parent
for suffix, source in [("one", "execute-quadratic-outline.ttf"), ("two", "execute-metrics.ttf")]:
    face = TTFont(here / source, recalcTimestamp=False)
    identity = "Execute Catalog " + suffix.title()
    names = {1: identity, 3: identity + " 1.0", 4: identity + " Regular",
             6: "ExecuteCatalog" + suffix.title() + "-Regular"}
    for record in face["name"].names:
        if record.nameID in names:
            record.string = names[record.nameID]
    face.save(here / ("execute-catalog-" + suffix + ".ttf"))
