import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { buttonFrame, edge, pushButton, systemColors } from "../../browser/windows-theme.js";

// Both PE architectures consume the same generated values as the Solid shell.
// Keep the corner model in one place. The center lines stretch at paint time.
export function writeWindowsTheme(work) {
  const rgb = c => "RGB(" + [c >>> 16, c >> 8 & 255, c & 255].join(",") + ")";
  const list = row => "{" + row.join(",") + "}";
  writeFileSync(join(work, "windows-colors.inc"), Object.entries(systemColors)
    .map(([key, color]) => "    [" + key + "]=" + rgb(color) + ",\n").join(""));
  const frames = pushButton.states.map((_, i) => {
    const pixels = buttonFrame(i + 1);
    return list(Array.from(pixels, argb => "0x" + argb.toString(16)));
  });
  writeFileSync(join(work, "windows-theme.inc"), [
    "enum { push_edge=" + edge + ", push_span=2*push_edge+1, push_inset=" + pushButton.content + " };",
    "static const SIZE push_minimum=" + list(pushButton.minimum) + ";",
    "static const SIZE push_natural=" + list(pushButton.natural) + ";",
    "static const SIZE push_sizing=" + list(pushButton.sizing) + ";",
    "static const COLORREF push_fill_hint=" + rgb(pushButton.fillHint) + ";",
    "static const COLORREF push_border_hint=" + rgb(pushButton.borderHint) + ";",
    "static const COLORREF push_text[]=" + list(pushButton.states.map(s => rgb(s.text))) + ";",
    "static const DWORD push_frames[][push_span*push_span]={\n" + frames.join(",\n") + "};",
    "static const WORD push_transitions[][6]={\n" + pushButton.transitions.map(list).join(",\n") + "};",
    "",
  ].join("\n"));
}
