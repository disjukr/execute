import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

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
        .replace("        memset(glyphs, 0, count * sizeof(*glyphs));",
          "        for (i = 0; i < count; ++i) glyphs[i] = 0;")
    ).join("\n\n"));
  writeFileSync(join(work, "dwrite.def"), "LIBRARY dwrite.dll\nEXPORTS\nDWriteCreateFactory @1\n");
  const run = (...args) => runCommand([zig, ...args], work);
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-iquote", work, "-c", join(import.meta.dirname, "dwrite.c"), "-o", "dwrite.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:dwrite.dll", "/def:dwrite.def", "dwrite.obj", "kernel32.lib", "ntdll.lib", "gdi32.lib");
  copyFileSync(join(work, "dwrite.dll"), join(out, "dwrite.dll"));
}
