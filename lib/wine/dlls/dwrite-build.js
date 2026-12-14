import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";
import { writeTextAnalyzer } from "./dwrite-analyzer-build.js";

export function buildDwrite(zig, wine, work, out, wineFunction) {
  const main = join(wine, "dlls/dwrite/main.c");
  const source = readText(main);
  const license = source.slice(0, indexOf(source, "#include"));
  writeFileSync(join(work, "wine-dwrite-localizedstrings.inc"), license + source.slice(
    indexOf(source, "struct localizedpair {"), indexOf(source, "HRESULT add_localizedstring(")));
  writeFileSync(join(work, "wine-dwrite-factory.inc"), license + [
    wineFunction(main, "dwritefactory_QueryInterface"),
    wineFunction(main, "dwritefactory7_GetSystemFontSet")
      .replace('    if (include_downloadable)\n        FIXME("Downloadable fonts are not supported.\\n");', ""),
    wineFunction(main, "dwritefactory_CreateTextAnalyzer")
      .replace("    *analyzer =", "    if (!analyzer) return E_POINTER;\n    *analyzer ="),
    wineFunction(main, "DWriteCreateFactory")
      .replace("*ret = NULL;", "if (!ret) return E_POINTER;\n    *ret = NULL;\n    if (!riid) return E_INVALIDARG;"),
  ].join("\n\n"));
  const font = join(wine, "dlls/dwrite/font.c");
  const fontSource = readText(font);
  writeFileSync(join(work, "wine-dwrite-fontface.inc"),
    fontSource.slice(0,indexOf(fontSource,"#include")) +
    ["dwritefontface_GetGlyphIndices","dwritefontface3_HasCharacter"].map(name =>
      wineFunction(font,name)
        .replace("struct dwrite_fontface *fontface = impl_from_IDWriteFontFace5(iface);",
          "const struct font_face *fontface = (const struct font_face *)iface;")
        .replaceAll("dwritefontface_get_glyph(fontface, ", "ExecuteFontGlyphIndex(fontface->row->face, ")
        .replace("    for (i = 0; i < count; ++i)\n        glyphs[i] =",
          "    if (count>=32 && ExecuteFontGlyphRun(fontface->row->face,codepoints,count,glyphs)) return S_OK;\n$&")
        .replace("        memset(glyphs, 0, count * sizeof(*glyphs));",
          "        for (i = 0; i < count; ++i) glyphs[i] = 0;")
    ).join("\n\n"));
  writeTextFormat(wine,work,wineFunction);
  writeTextAnalyzer(wine,work,wineFunction);
  writeFileSync(join(work, "dwrite.def"), "LIBRARY dwrite.dll\nEXPORTS\nDWriteCreateFactory @1\n");
  const run = (...args) => runCommand([zig, ...args], work);
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-iquote", work, "-c", join(import.meta.dirname, "dwrite.c"), "-o", "dwrite.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:dwrite.dll", "/def:dwrite.def", "dwrite.obj", "kernel32.lib", "ntdll.lib", "gdi32.lib");
  copyFileSync(join(work, "dwrite.dll"), join(out, "dwrite.dll"));
}

function writeTextFormat(wine,work,wineFunction) {
  const format=join(wine,"dlls/dwrite/format.c");
  const source=readText(format);
  const types=readText(join(wine,"dlls/dwrite/dwrite_private.h"));
  const structures=types.slice(indexOf(types,"struct dwrite_textformat_data\n"),
    indexOf(types,"struct dwrite_textformat *unsafe_impl_from_IDWriteTextFormat"));
  const baseMethods=source.slice(indexOf(source,"static HRESULT WINAPI dwritetextformat_QueryInterface"),
    indexOf(source,"static HRESULT WINAPI dwritetextformat1_SetVerticalGlyphOrientation"));
  const vtable=source.slice(indexOf(source,"static const IDWriteTextFormat3Vtbl dwritetextformatvtbl"),
    indexOf(source,"    dwritetextformat1_SetVerticalGlyphOrientation,"));
  writeFileSync(join(work,"wine-dwrite-textformat.inc"),[
    source.slice(0,indexOf(source,"#include")),
    structures.replace(/^    .*\b(?:last_line_wrapping|vertical_orientation|optical_alignment|automatic_axes|fallback|axis_values|axis_values_count);\n/gm,""),
    source.slice(indexOf(source,"void release_format_data("),indexOf(source,"HRESULT format_set_font_axisvalues"))
      .replace("    if (data->fallback)\n        IDWriteFontFallback_Release(data->fallback);\n","")
      .replace("    free(data->axis_values);\n","")
      .replace(/^((?:void release_format_data|HRESULT format_set_)[^(]*)\(/gm,"static $1(")
      .replace("    if ((UINT32)trimming->granularity", "    if (!trimming) return E_INVALIDARG;\n    if ((UINT32)trimming->granularity")
      .replace(/    if \(changed\) \{[^}]+\n    }\n\n/,"")
      .replace("    if (changed)\n        *changed = !!memcmp(spacing, &format->spacing, sizeof(*spacing));\n\n","")
      .replace("    format->trimming = *trimming;", "    if (trimming_sign) IDWriteInlineObject_AddRef(trimming_sign);\n    format->trimming = *trimming;")
      .replace("    if (format->trimmingsign)\n        IDWriteInlineObject_AddRef(format->trimmingsign);\n",""),
    baseMethods.replace(/    if \(IsEqualIID\(riid, &IID_IDWriteTextFormat3\)[\s\S]+?IsEqualIID\(riid, &IID_IDWriteTextFormat\)/,
      "    if (!obj) return E_POINTER;\n    if (IsEqualIID(riid, &IID_IDWriteTextFormat)")
      .replace("    *collection = format->format.collection;","    if (!collection) return E_POINTER;\n" +
        "    *collection = format->format.collection;\n    if (!*collection) return E_NOTIMPL;")
      .replace("    *options = format->format.trimming;","    if (!options || !trimming_sign) return E_POINTER;\n    *options = format->format.trimming;")
      .replace("    *method = format->format.spacing.method;","    if (!method || !spacing || !baseline) return E_POINTER;\n    *method = format->format.spacing.method;")
      .replaceAll(/(    if \(size <= format->format\.(?:family_len|locale_len)\))/g,"    if (!name) return E_POINTER;\n$1"),
    vtable+"};\n",
    wineFunction(format,"create_text_format")
      .replace("HRESULT create_text_format","static HRESULT create_text_format")
      .replace("    *out = NULL;","    if (!out) return E_POINTER;\n    *out = NULL;\n    if (!family_name || !locale || !__builtin_isfinite(size)) return E_INVALIDARG;")
      .replaceAll("wcsdup(","duplicate_format_string(")
      .replace("    wcslwr(object->format.locale);",
        "    if (!object->format.family_name || !object->format.locale)\n    {\n" +
        "        release_format_data(&object->format);\n        free(object);\n        return E_OUTOFMEMORY;\n    }\n" +
        "    for (WCHAR *p = object->format.locale; *p; ++p) *p = RtlDowncaseUnicodeChar(*p);")
      .replace("    object->format.last_line_wrapping = TRUE;\n","")
      .replace("    IDWriteFontCollection_AddRef(object->format.collection);","    if (collection) IDWriteFontCollection_AddRef(collection);"),
  ].join("\n").replaceAll("IDWriteTextFormat3","IDWriteTextFormat"));
}
