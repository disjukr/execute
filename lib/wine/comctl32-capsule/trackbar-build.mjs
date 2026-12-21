import {readFileSync} from "node:fs";
import {join} from "node:path";

// Use the same classic control for the two guest ABIs, including Wine's
// value/coordinate conversion, capture, keyboard handling and notifications.
export function trackbarSource(wine) {
  const text=readFileSync(join(wine,"dlls/comctl32/trackbar.c"),"utf8").replaceAll("\r","");
  const start=text.indexOf("typedef struct\n{"), end=text.indexOf("void TRACKBAR_Register (void)");
  if (start<0 || end<=start) throw Error("Wine trackbar layout changed");
  return text.slice(start,end)
    .replace("CreatePenIndirect(&ticPen)", "CreatePen(ticPen.lopnStyle,ticPen.lopnWidth.x,ticPen.lopnColor)")
    .replace("floor(pos + 0.5)", "round_position(pos)")
    .replaceAll("comctl32_color.clr3dHilight","GetSysColor(COLOR_3DHILIGHT)")
    .replaceAll("comctl32_color.clr3dFace","GetSysColor(COLOR_3DFACE)")
    .replaceAll("comctl32_color.clrWindow","GetSysColor(COLOR_WINDOW)")
    .replace("HBRUSH brush;","HBRUSH brush, pattern=NULL;")
    .replace("brush = COMCTL32_hPattern55AABrush;", "brush = pattern = thumb_pattern();")
    .replace("PointDepth = TRACKBAR_FillThumb(infoPtr, hdc, brush);",
      "$&\n    if (pattern) DeleteObject(pattern);")
    .replace("COMCTL32_OpenThemeForWindow (hwnd, L\"Trackbar\");","")
    .replace("COMCTL32_CloseThemeForWindow (infoPtr->hwndSelf);","")
    .replace("COMCTL32_IsThemed (infoPtr->hwndSelf)", "FALSE")
    .replace('return COMCTL32_ThemeChanged (infoPtr->hwndSelf, L"Trackbar", TRUE, FALSE);',
      "InvalidateRect(hwnd,NULL,TRUE); return 0;");
}
