"""Regenerate original private/peer face fixtures; no build dependency."""
from pathlib import Path
from fontTools.ttLib import TTFont

here = Path(__file__).parent
for suffix in ("Private", "Peer"):
    font = TTFont(here.parent / "execute-metrics.ttf", recalcTimestamp=False)
    labels = {1: f"Execute {suffix}", 3: f"Execute Metrics {suffix} 1.0",
              4: f"Execute {suffix} Regular", 6: f"Execute{suffix}-Regular"}
    for name in font["name"].names:
        if name.nameID in labels:
            name.string = labels[name.nameID].encode(name.getEncoding())
    font.save(here / f"{suffix.lower()}.ttf")
