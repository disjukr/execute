import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { readText } from "../../build-tools.js";
import { readWineWin32uAmd64Table } from "./abi.mjs";

export function generateWineWin32uServices(wine, work) {
  const table = readWineWin32uAmd64Table(readText(join(wine, "dlls/win32u/win32syscalls.h")));
  function service(name, slots) {
    const entry = table.get(name);
    if (entry?.argumentSlots !== slots) throw Error(`Unexpected Wine ${name} ABI`);
    return entry.number;
  }

  // The selectors in these enums are Wine-specific, not Win32k syscall numbers.
  const ntuser = readText(join(wine, "include/ntuser.h"));
  function selector(call, name, qualifiedName = `${call}_${name}`) {
    const anchor = `/* ${call} codes, not compatible with Windows */`;
    const block = /^\s*enum\s*\{([^}]+)\}/.exec(ntuser.split(anchor)[1] ?? "")?.[1];
    if (!block) throw Error(`Pinned Wine ${call} selector enum not found`);
    const selectors = block.replace(/\/\*[^*]*\*\//g, "").split(",").map(s => s.trim()).filter(Boolean);
    if (selectors.some(s => !/^\w+$/.test(s)))
      throw Error(`Unexpected Wine ${call} selector declaration`);
    const number = selectors.indexOf(qualifiedName);
    if (number < 0) throw Error(`Pinned Wine ${call}_${name} selector not found`);
    return number;
  }
  const threadState = /typedef enum _USERTHREADSTATECLASS\s*\{([^}]+)\}/.exec(ntuser)?.[1]
    .split(',').map(entry => entry.trim()).filter(Boolean);
  if (!threadState?.length || threadState.some(entry => !/^UserThreadState\w+$/.test(entry)))
    throw Error("Unexpected Wine USERTHREADSTATECLASS declaration");
  function threadStateSelector(name) {
    const number=threadState.indexOf(`UserThreadState${name}`);
    if (number<0) throw Error(`Pinned Wine UserThreadState${name} selector not found`);
    return number;
  }
  const messageCall = ntuser.split("/* NtUserMessageCall codes */")[1]?.split("};")[0];
  const defWindowProc = /\bNtUserDefWindowProc\s*=\s*(0x[0-9a-f]+)\s*,/i.exec(messageCall ?? "")?.[1];
  if (!defWindowProc) throw Error("Pinned Wine NtUserDefWindowProc operation not found");
  const windowInfo = /typedef enum _WINDOWINFOCLASS\s*\{([^}]+)\}/.exec(ntuser)?.[1]
    .replace(/\/\*[^*]*\*\//g, "").split(",").map(entry=>entry.trim()).filter(Boolean);
  const windowIsHung=windowInfo?.indexOf("WindowIsHung");
  if (!(windowIsHung>=0) || windowInfo.some(entry=>!/^Window\w+$/.test(entry)))
    throw Error("Unexpected Wine WINDOWINFOCLASS declaration");
  const ntgdi = readText(join(wine, "include/ntgdi.h"));
  // SetBkColor/TextColor are selectors within Wine's private DCDword
  // operation, not additions to the public/native syscall numbering.
  const dcSet = /enum\s*\{\s*NtGdiSetMapMode\s*=\s*8\s*,([^}]+)\}/.exec(ntgdi)?.[1];
  if (!dcSet) throw Error("Pinned Wine GDI setter selector enum not found");
  const dcSetSelectors=new Map();
  let dcSelector=8;
  for (const entry of dcSet.replace(/\/\*[^*]*\*\//g,"").split(",").map(s=>s.trim()).filter(Boolean)) {
    const pair=/^(NtGdiSet\w+)(?:\s*=\s*([0-9]+))?$/.exec(entry);
    if (!pair) throw Error("Unexpected Wine GDI setter selector declaration");
    dcSelector=pair[2] ? Number(pair[2]) : dcSelector+1;
    dcSetSelectors.set(pair[1],dcSelector);
  }
  function dcSetSelector(name) {
    const value=dcSetSelectors.get(name);
    if (!value) throw Error(`Pinned Wine GDI selector ${name} not found`);
    return value;
  }
  function gdiType(name) {
    const begin = ntgdi.indexOf(`typedef struct ${name}\n`);
    const end = ntgdi.indexOf("\n}", begin);
    if (begin < 0 || end < 0) throw Error(`Pinned Wine ${name} not found`);
    return ntgdi.slice(begin, end + 2) + ` ${name};`;
  }
  const types = {UINT64:"uint64_t", UINT:"uint32_t", USHORT:"uint16_t", ULONG:"uint32_t",
    DWORD:"uint32_t", LONG:"int32_t", COLORREF:"uint32_t", WORD:"uint16_t", UCHAR:"uint8_t",
    INT:"int32_t", FLOAT:"float", POINT:"struct wine_gdi_point", SIZE:"struct wine_gdi_point",
    RECT:"struct wine_gdi_rect", RECTL:"struct wine_gdi_rect"};
  const gdiObjects = readText(join(wine, "dlls/win32u/gdiobj.c"));
  const wingdi = readText(join(wine, "include/wingdi.h"));
  function gdiDefine(source, name) {
    const value = new RegExp(`^#define ${name}\\s+(0x[0-9a-f]+|[0-9]+)\\b`, "mi").exec(source)?.[1];
    if (!value) throw Error(`Pinned Wine GDI constant ${name} not found`);
    return value;
  }
  writeFileSync(join(work, "win32u-gdi-abi.h"), [
    // Emit only the ABI types and constants, in freestanding fixed-width spelling.
    ntgdi.slice(0, ntgdi.indexOf("#ifndef _NTGDI_")),
    "struct wine_gdi_point { int32_t x,y; };",
    "struct wine_gdi_rect { int32_t left,top,right,bottom; };",
    ...["_GDI_HANDLE_ENTRY", "DC_ATTR"].map(name => gdiType(name)
      .replace(/\b[A-Z][A-Z0-9]+\b/g, word => types[word] ?? word)),
    ...["GDI_MAX_HANDLE_COUNT", "NTGDI_OBJ_MEMDC", "NTGDI_OBJ_BITMAP", "NTGDI_OBJ_SURF",
      "NTGDI_OBJ_FONT", "NTGDI_HANDLE_TYPE_SHIFT",
      "NTGDI_HANDLE_STOCK_OBJECT"].map(name => `#define ${name} ${gdiDefine(ntgdi, name)}`),
    "#define WINE_GDI_STOCK_BITMAP_INDEX (" + gdiDefine(gdiObjects, "FIRST_GDI_HANDLE") +
      " + " + gdiDefine(wingdi, "STOCK_LAST") + " + 1)",
    "#define WINE_GDI_STOCK_FONT_INDEX (" + gdiDefine(gdiObjects, "FIRST_GDI_HANDLE") +
      " + " + gdiDefine(wingdi, "SYSTEM_FONT") + ")",
  ].join("\n"));
  const constants = {
    WINE_GDI_CREATE_COMPATIBLE_DC_SERVICE: service("NtGdiCreateCompatibleDC", 1),
    WINE_GDI_DELETE_OBJECT_APP_SERVICE: service("NtGdiDeleteObjectApp", 1),
    WINE_GDI_CREATE_DIB_SECTION_SERVICE: service("NtGdiCreateDIBSection", 9),
    WINE_GDI_SELECT_BITMAP_SERVICE: service("NtGdiSelectBitmap", 2),
    WINE_GDI_GET_DC_DWORD_SERVICE: service("NtGdiGetDCDword", 3),
    WINE_GDI_GET_OBJECT_SERVICE: service("NtGdiExtGetObjectW", 3),
    WINE_GDI_GET_DC_OBJECT_SERVICE: service("NtGdiGetDCObject", 2),
    WINE_GDI_ADD_MEM_FONT_SERVICE: service("NtGdiAddFontMemResourceEx", 5),
    WINE_GDI_REMOVE_MEM_FONT_SERVICE: service("NtGdiRemoveFontMemResourceEx", 1),
    WINE_GDI_CREATE_FONT_SERVICE: service("NtGdiHfontCreate", 5),
    WINE_GDI_SELECT_FONT_SERVICE: service("NtGdiSelectFont", 2),
    WINE_GDI_GET_TEXT_METRICS_SERVICE: service("NtGdiGetTextMetricsW", 3),
    WINE_GDI_GET_FONT_DATA_SERVICE: service("NtGdiGetFontData", 5),
    WINE_GDI_GET_GLYPH_INDICES_SERVICE: service("NtGdiGetGlyphIndicesW", 5),
    WINE_GDI_GET_GLYPH_OUTLINE_SERVICE: service("NtGdiGetGlyphOutline", 8),
    WINE_GDI_GET_TEXT_FACE_SERVICE: service("NtGdiGetTextFaceW", 4),
    WINE_GDI_GET_TEXT_EXTENT_SERVICE: service("NtGdiGetTextExtentExW", 8),
    WINE_GDI_EXT_TEXT_OUT_SERVICE: service("NtGdiExtTextOutW", 9),
    WINE_GDI_GET_AND_SET_DC_DWORD_SERVICE: service("NtGdiGetAndSetDCDword", 4),
    WINE_GDI_BITBLT_SERVICE: service("NtGdiBitBlt", 11),
    WINE_GDI_ALPHA_BLEND_SERVICE: service("NtGdiAlphaBlend", 12),
    WINE_GDI_SET_BK_COLOR_SELECTOR: dcSetSelector("NtGdiSetBkColor"),
    WINE_GDI_SET_TEXT_COLOR_SELECTOR: dcSetSelector("NtGdiSetTextColor"),
    // Execute opt-in extension; not a Wine or Windows DCDword selector.
    EXECUTE_WINE_GDI_BACKING_SCALE_SELECTOR: 0x45584401,
    WINE_QUERY_WINDOW_SERVICE: service("NtUserQueryWindow", 2),
    WINE_WINDOW_IS_HUNG_CLASS: windowIsHung,
    WINE_IS_WINDOW_UNICODE_SELECTOR: selector("NtUserCallHwnd","IsWindowUnicode"),
    WINE_BUILD_HWND_LIST_SERVICE: service("NtUserBuildHwndList", 8),
    WINE_SET_FOCUS_SERVICE: service("NtUserSetFocus", 1),
    WINE_GET_KEYBOARD_STATE_SERVICE: service("NtUserGetKeyboardState", 1),
    WINE_GET_KEY_STATE_SERVICE: service("NtUserGetKeyState", 1),
    WINE_GET_ASYNC_KEY_STATE_SERVICE: service("NtUserGetAsyncKeyState", 1),
    WINE_GET_CURSOR_POS_SERVICE: service("NtUserGetCursorPos", 1),
    WINE_GET_PROP_SERVICE: service("NtUserGetProp", 2),
    WINE_SET_PROP_SERVICE: service("NtUserSetProp", 3),
    WINE_REMOVE_PROP_SERVICE: service("NtUserRemoveProp", 2),
    WINE_CALL_TWO_PARAM_SERVICE: service("NtUserCallTwoParam", 3),
    WINE_MONITOR_FROM_RECT_SELECTOR: selector("NtUserCallTwoParam","MonitorFromRect"),
    WINE_GET_MONITOR_INFO_SELECTOR: selector("NtUserCallTwoParam","GetMonitorInfo"),
    WINE_GET_GUI_THREAD_INFO_SERVICE: service("NtUserGetGUIThreadInfo", 2),
    WINE_CALL_NO_PARAM_SERVICE: service("NtUserCallNoParam", 1),
    WINE_GET_DESKTOP_WINDOW_SELECTOR: selector("NtUserCallNoParam", "GetDesktopWindow"),
    WINE_GET_WINDOW_ANCESTOR_SERVICE: service("NtUserGetAncestor", 2),
    WINE_GET_LAST_ACTIVE_POPUP_SELECTOR: selector("NtUserCallHwnd", "GetLastActivePopup"),
    WINE_MESSAGE_CALL_SERVICE: service("NtUserMessageCall", 7),
    WINE_MESSAGE_DEF_WINDOW_PROC: Number(defWindowProc),
    WINE_GET_FOREGROUND_WINDOW_SERVICE: service("NtUserGetForegroundWindow", 0),
    WINE_GET_THREAD_STATE_SERVICE: service("NtUserGetThreadState", 1),
    WINE_THREAD_STATE_FOCUS_WINDOW: threadStateSelector("FocusWindow"),
    WINE_THREAD_STATE_ACTIVE_WINDOW: threadStateSelector("ActiveWindow"),
    WINE_NTUSER_CALL_HWND_SERVICE: service("NtUserCallHwnd", 2),
    WINE_NTUSER_CALL_HWND_PARAM_SERVICE: service("NtUserCallHwndParam", 3),
    WINE_NTUSER_SET_WINDOW_LONG_SERVICE: service("NtUserSetWindowLong", 4),
    WINE_NTUSER_SET_WINDOW_LONG_PTR_SERVICE: service("NtUserSetWindowLongPtr", 4),
    WINE_REGISTER_WINDOW_MESSAGE_SERVICE: service("NtUserRegisterWindowMessage", 1),
    WINE_GET_CLIPBOARD_FORMAT_NAME_SERVICE: service("NtUserGetClipboardFormatName", 3),
    WINE_GET_PROCESS_DPI_CONTEXT_SERVICE: service("NtUserGetProcessDpiAwarenessContext", 1),
    WINE_GET_WINDOW_TEXT_SERVICE: service("NtUserInternalGetWindowText", 3),
    WINE_GET_WINDOW_TEXT_LENGTH_SELECTOR: selector("NtUserCallHwnd", "GetWindowTextLength"),
    WINE_GET_CLASS_NAME_SERVICE: service("NtUserGetClassName", 3),
    WINE_NTUSER_IS_WINDOW_SELECTOR: selector("NtUserCallHwnd", "IsWindow"),
    WINE_GET_PARENT_SELECTOR: selector("NtUserCallHwnd", "GetParent"),
    WINE_GET_FULL_WINDOW_HANDLE_SELECTOR: selector("NtUserCallHwnd", "GetFullWindowHandle", "NtUserGetFullWindowHandle"),
    WINE_IS_CHILD_SELECTOR: selector("NtUserCallHwndParam", "IsChild"),
    WINE_IS_WINDOW_VISIBLE_SELECTOR: selector("NtUserCallHwnd", "IsWindowVisible"),
    WINE_IS_WINDOW_ENABLED_SELECTOR: selector("NtUserCallHwnd", "IsWindowEnabled"),
    WINE_GET_DPI_FOR_WINDOW_SELECTOR: selector("NtUserCallHwnd", "GetDpiForWindow"),
    WINE_GET_WINDOW_DPI_CONTEXT_SELECTOR: selector("NtUserCallHwnd", "GetWindowDpiAwarenessContext"),
    WINE_GET_WINDOW_THREAD_SELECTOR: selector("NtUserCallHwndParam", "GetWindowThread"),
    WINE_GET_WINDOW_RELATIVE_SELECTOR: selector("NtUserCallHwndParam", "GetWindowRelative"),
    WINE_GET_WINDOW_RECT_SELECTOR: selector("NtUserCallHwndParam", "GetWindowRect"),
    WINE_GET_CLIENT_RECT_SELECTOR: selector("NtUserCallHwndParam", "GetClientRect"),
    WINE_MAP_WINDOW_POINTS_SELECTOR: selector("NtUserCallHwndParam", "MapWindowPoints"),
    WINE_CLIENT_TO_SCREEN_SELECTOR: selector("NtUserCallHwndParam", "ClientToScreen"),
    WINE_SCREEN_TO_CLIENT_SELECTOR: selector("NtUserCallHwndParam", "ScreenToClient"),
    WINE_GET_WINDOW_LONG_A: selector("NtUserCallHwndParam", "GetWindowLongA"),
    WINE_GET_WINDOW_LONG_W: selector("NtUserCallHwndParam", "GetWindowLongW"),
    WINE_GET_WINDOW_LONG_PTR_A: selector("NtUserCallHwndParam", "GetWindowLongPtrA"),
    WINE_GET_WINDOW_LONG_PTR_W: selector("NtUserCallHwndParam", "GetWindowLongPtrW"),
    // Execute extension, not an upstream Wine or Windows selector. The
    // optional full Wine USER32 overlay uses this exact, reserved value.
    EXECUTE_IS_WINDOW_IN_DESTROY_SELECTOR: 0x45584501,
  };
  writeFileSync(join(work, "win32u-services.h"), Object.entries(constants)
    .map(([name, value]) => `#define ${name} ${value}\n`).join(""));
  return Object.entries(constants).map(([name, value]) => `const ${name} = ${value};`);
}
