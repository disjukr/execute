import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf} from "../../build-tools.js";

export function prepareImeWindows(wine,work,wineFunction) {
  const get=name=>wineFunction(join(wine,"dlls/imm32/imm.c"),name);
  const query=wineFunction(join(wine,"dlls/imm32/ime.c"),"ImeInquire");
  const setForm=get("ImmSetCompositionWindow");
  const property=get("ImmGetProperty");
  const layout=name=>get(name+"W")
    .replace("swprintf( path, ARRAY_SIZE(path), layouts_formatW, (ULONG)(ULONG_PTR)hkl );",
      "format_layout_path(path,hkl);")
    .replaceAll("wcslen(", "lstrlenW(")
    .replace("if (!buffer) return size;", "if (!buffer || !length) return size;");
  // Reserve a terminator when Wine converts the name into an ANSI buffer.
  const ansi=name=>get(name+"A")
    .replace("    WCHAR *bufferW;", "    WCHAR *bufferW;\n    if (bufferA && !lengthA) return 0;")
    .replace("bufferA ? lengthA : 0", "bufferA ? lengthA - 1 : 0")
    .replace("    lengthA = WideCharToMultiByte", "    if (bufferA && lengthA == 1) lengthA = 0;\n    else lengthA = WideCharToMultiByte");
  writeFileSync(join(work,"wine-imm32-ui.inc"),[
    // Keep the Wine provider's caps in sync with the SCS_SETSTR support in imm32.c.
    "static void ime_capabilities(IMEINFO *info) {",
    query.slice(indexOf(query,"    info->fdwProperty"),indexOf(query,"    return TRUE;"))
      .replace(/    \/\* Tell App [^\n]*\n    info->fdwSCSCaps = 0;/,"    info->fdwSCSCaps = SCS_CAP_COMPSTR;"),
    "}",
    property.replace("    struct ime *ime;", "    IMEINFO info={0};")
      .replace("if (!(ime = ime_acquire( hkl ))) return 0;", "if (!ImmIsIME(hkl)) return 0;\n    ime_capabilities(&info);")
      .replaceAll("ime->info.","info.").replace("    ime_release( ime );",""),
    ...["ImmIsUIMessageA","ImmIsUIMessageW","ImmGetVirtualKey","ImmSetCandidateWindow"].map(get),
    ...["ImmSetCompositionFontA","ImmSetCompositionFontW","ImmGetCompositionFontA","ImmGetCompositionFontW"]
      .map(name=>get(name).replace(/(LOGFONT[AW] font[AW]);/g,"$1 = {0};")),
    get("ImmGetCompositionWindow").replace("    INPUTCONTEXT *ctx;","    INPUTCONTEXT *ctx;\n    if (!composition) return FALSE;"),
    get("ImmGetCandidateWindow").replace("if (!candidate)", "if (!candidate || index >= ARRAY_SIZE(ctx->cfCandForm))"),
    setForm.replace("    INPUTCONTEXT *ctx;","    INPUTCONTEXT *ctx;\n    if (!composition) return FALSE;")
      .replace(/NtUserCallTwoParam\([^;]*NtUserCallTwoParam_SetIMECompositionRect \);/,
        "set_composition_rect(ctx->hWnd, &rect);")
      .replace("    ImmUnlockIMC( himc );","    else set_composition_rect(ctx->hWnd, NULL);\n    ImmUnlockIMC( himc );"),
    ...["ImmGetDescription","ImmGetIMEFileName"].flatMap(name=>[layout(name),ansi(name)]),
  ].join("\n"));
}
