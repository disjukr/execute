import { copyFileSync, mkdirSync, writeFileSync } from "node:fs";
import { basename, join } from "node:path";
import { indexOf, readText, runCommand } from "../../../build-tools.js";

const local = name => join(import.meta.dirname, name);
const source = path => readText(path).replaceAll("\r\n", "\n");

function replaceBlock(text, first, after, replacement = "") {
  const start = indexOf(text, first);
  return text.slice(0, start) + replacement + text.slice(indexOf(text, after, start + first.length));
}

// Use the same memory-face implementation as Wine's Unix backend. The guest
// is all AMD64 so no Unix dynamic loading or WOW64 argument conversion is needed.
function rasterizer(text) {
  const part = (start, end) => text.slice(indexOf(text, start), indexOf(text, end, indexOf(text, start)));
  return [
    part("/*", "#if 0"),
    part("#include <ft2build.h>", "#endif /* HAVE_FT2BUILD_H"),
    part('#include "ntstatus.h"', "#ifdef SONAME_LIBFREETYPE"),
    "static FT_Library library;",
    part("#define FaceFromObject", "static NTSTATUS process_attach").replaceAll("pFT_", "FT_"),
    "static NTSTATUS process_attach(void *args) { return FT_Init_FreeType(&library) ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS; }",
    part("static NTSTATUS process_detach", "#else /* SONAME_LIBFREETYPE */").replaceAll("pFT_", "FT_"),
    "typedef NTSTATUS (*unixlib_entry_t)(void *);",
    part("const unixlib_entry_t __wine_unix_call_funcs", "#ifdef _WIN64"),
    "NTSTATUS backend(unsigned op, void *args) { return __wine_unix_call_funcs[op](args); }",
  ].join("\n");
}

function gdi(text) {
  // Execute exposes selected font bytes through GetFontData. Wine's private
  // GDI instance IDs and path rasterizer are unavailable in the browser DC.
  text = replaceBlock(text, "struct font_realization_info", "static HRESULT WINAPI gdiinterop_CreateBitmapRenderTarget",
    source(local("hdc.inc")));
  text = replaceBlock(text, "static HRESULT WINAPI memresourcestream_QueryInterface", "HRESULT create_gdiinterop(");
  text = replaceBlock(text, "struct memresource_stream\n", "static inline int get_dib_stride");
  text = replaceBlock(text, "static inline struct memresource_stream", "static HRESULT WINAPI rendertarget_QueryInterface");
  text = replaceBlock(text, "static inline struct rendertarget *impl_from_ID2D1", "static inline struct gdiinterop");
  text = replaceBlock(text, "if (rendermode == DWRITE_RENDERING_MODE1_OUTLINE)", "    m = target->m;",
    "if (rendermode == DWRITE_RENDERING_MODE1_OUTLINE) rendermode = DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC;\n");
  return text.replace("IDWriteFontFileLoader IDWriteFontFileLoader_iface;", "IDWriteInMemoryFontFileLoader *memory;")
    .replace("interop->IDWriteFontFileLoader_iface.lpVtbl = &memresourceloadervtbl;", [
      "HRESULT hr = create_inmemory_fileloader(&interop->memory);",
      "    if (FAILED(hr)) { free(interop); return hr; }",
      "    hr = IDWriteFactory7_RegisterFontFileLoader(factory, (IDWriteFontFileLoader *)interop->memory);",
      "    if (FAILED(hr)) { IDWriteInMemoryFontFileLoader_Release(interop->memory); free(interop); return hr; }",
    ].join("\n"))
    .replace("IDWriteFactory7_RegisterFontFileLoader(factory, &interop->IDWriteFontFileLoader_iface);", "")
    .replace("&interop->IDWriteFontFileLoader_iface);", "(IDWriteFontFileLoader *)interop->memory);\n        IDWriteInMemoryFontFileLoader_Release(interop->memory);")
    .replace("CreateBitmap(1, 1, 1, 1, NULL)", "CreateCompatibleBitmap(target->hdc, 1, 1)")
    .replace("SetGraphicsMode(target->hdc, GM_ADVANCED);", "")
    .replace("target->ID2D1SimplifiedGeometrySink_iface.lpVtbl = &rendertargetsinkvtbl;", "");
}

// Wine races concurrent system collection builders and discards the loser.
// In a browser this duplicates every font mapping and serializes two copies
// of the same work at the stream cache. Let only one caller construct
// each family model and keep the collection alive for the factory lifetime.
function serializeFontDiscovery(text) {
  const start = indexOf(text, "static HRESULT factory_get_system_collection(");
  const after = indexOf(text, "static HRESULT WINAPI dwritefactory_QueryInterface", start);
  const create = text.slice(start, after);
  const signature = create.slice(0, indexOf(create, "{"));
  const wrapped = create.replace("factory_get_system_collection(", "factory_build_system_collection(")
    + signature + [
      "{",
      "    HRESULT hr;",
      "    if ((unsigned)family_model >= ARRAY_SIZE(factory->collection_cs))",
      "        return factory_build_system_collection(factory, family_model, riid, out);",
      "    EnterCriticalSection(&factory->collection_cs[family_model]);",
      "    hr = factory_build_system_collection(factory, family_model, riid, out);",
      "    LeaveCriticalSection(&factory->collection_cs[family_model]);",
      "    return hr;",
      "}", "", "",
    ].join("\n");
  // The factory destructor releases each cached collection separately
  // from the one held by system font fallback. Transfer the builder's
  // initial reference to the cache. QueryInterface provides the caller's.
  return (text.slice(0, start) + wrapped + text.slice(after))
    .replace("    IDWriteFontCollection_Release(factory->system_collections[family_model]);\n", "")
    .replace("    memset(&factory->system_set, 0, sizeof(factory->system_set));",
      "    free(factory->system_set.entries);\n$&")
    .replace("    IDWriteFontCollection *system_collections[",
      "    CRITICAL_SECTION collection_cs[DWRITE_FONT_FAMILY_MODEL_WEIGHT_STRETCH_STYLE + 1];\n$&")
    .replace("    InitializeCriticalSectionEx(&factory->cs,",
      "    for (unsigned i=0; i<ARRAY_SIZE(factory->collection_cs); ++i)\n        InitializeCriticalSectionEx(&factory->collection_cs[i], 0, 0);\n$&")
    .replace("    DeleteCriticalSection(&factory->cs);",
      "    for (unsigned i=0; i<ARRAY_SIZE(factory->collection_cs); ++i)\n        DeleteCriticalSection(&factory->collection_cs[i]);\n$&");
}

function localStreams(text) {
  // The family name is required and independent of the face metrics.
  // Read it first so a forward read of 'name' also covers a following
  // 'post' table. Reading 'post' first usually misses the adjacent name.
  const properties = indexOf(text, "    opentype_get_font_properties(&stream_desc, &props);");
  const family = indexOf(text, "    if (FAILED(hr = opentype_get_font_familyname(", properties);
  const style = indexOf(text, "    data->style = props.style;", family);
  text = text.slice(0, properties) + text.slice(family, style) + text.slice(properties, family) + text.slice(style);
  const start = indexOf(text, "HRESULT get_system_fontcollection(");
  const end = indexOf(text, "static HRESULT eudc_collection_add_family", start);
  const discover = text.slice(start, end)
    .replace("    *collection = NULL;", "$&\n    font_discovery(TRUE);")
    .replace("    return hr;", "    font_discovery(FALSE);\n$&");
  text = text.slice(0, start) + "static void font_discovery(BOOL begin);\n" + discover + text.slice(end);
  const fromFace = indexOf(text, "static HRESULT get_fontface_from_font(");
  text = text.slice(0, fromFace)
    + "static HRESULT face_stream(IDWriteFontFile *, IDWriteFontFileStream **);\n"
    + text.slice(fromFace).replace("get_filestream_from_file(data->file, &desc.stream)",
      "face_stream(data->file, &desc.stream)");
  const fromSet = indexOf(text, "HRESULT create_font_collection_from_set(");
  text = text.slice(0, fromSet)
    + "static HRESULT collection_stream(IDWriteFontFile *, BOOL, IDWriteFontFileStream **);\n"
    + text.slice(fromSet).replace("get_filestream_from_file(entry->file, &stream)",
      "collection_stream(entry->file, set->is_system, &stream)");
  text = replaceBlock(text, "    GetFileSizeEx(file, &size);\n    mapping = CreateFileMappingW",
    "    if (!(stream = malloc(sizeof(*stream))))",
    "    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0)\n    {\n        CloseHandle(file);\n        return E_FAIL;\n    }\n\n");
  return text.replace("struct local_cached_stream\n{", "$&\n    struct local_cached_stream *discovery_next;\n    IDWriteFontFile *discovery_file;\n    BOOL discovering;")
    .replace("        free(collection->family_data);", "        free(collection->set.entries);\n$&")
    .replace("    const void *file_ptr;", [
      "    HANDLE file;",
      "    CRITICAL_SECTION cs;",
      "    struct font_fragment *fragments;",
      "$&",
    ].join("\n"))
    .replace("static struct dwrite_localfontfileloader local_fontfile_loader;",
      match => match + "\n\n" + source(local("local-stream.inc")))
    .replace("        UnmapViewOfFile(stream->file_ptr);", "        close_local_stream(stream);")
    .replace("    *fragment_start = (char *)stream->file_ptr + offset;\n    return S_OK;",
      "    return read_local_fragment(stream, offset, fragment_size, fragment_start, fragment_context);")
    .replace("    TRACE_(dwrite_file)(\"%p, %p.\\n\", iface, fragment_context);",
      "$&\n    if (fragment_context) IDWriteFontFileStream_Release((IDWriteFontFileStream *)fragment_context);")
    .replace("create_localfontfilestream(const void *file_ptr,", "create_localfontfilestream(HANDLE file,")
    .replace("    object->file_ptr = file_ptr;", "    object->file = file;\n    InitializeCriticalSection(&object->cs);")
    .replace("    HANDLE file, mapping;", "    HANDLE file;")
    .replace("    void *file_ptr;\n", "")
    .replaceAll("UnmapViewOfFile(file_ptr);", "CloseHandle(file);")
    .replace("create_localfontfilestream(file_ptr,", "create_localfontfilestream(file,")
    .replace("opentype_get_glyph_image_formats(&fontface->IDWriteFontFace5_iface)",
      "opentype_get_glyph_image_formats(&fontface->IDWriteFontFace5_iface, &stream_desc)")
    .replace("        list_add_head(&loader->streams, &stream->entry);", "$&\n        retain_discovery_stream(stream);");
}

function withFontStream(text) {
  return text.replace("opentype_get_glyph_image_formats(IDWriteFontFace5 *fontface)",
    "opentype_get_glyph_image_formats(IDWriteFontFace5 *fontface, const struct file_stream_desc *desc)");
}

function metadataTables(text) {
  // Keep Wine's SFNT and TTC directory traversal, including its ordinary
  // full-table entry point. Only the metadata readers opt into a prefix.
  const start = indexOf(text, "HRESULT opentype_try_get_font_table(");
  const end = indexOf(text, "static HRESULT opentype_get_font_table(", start);
  const table = replaceBlock(text.slice(start, end),
    "                if (table_size)\n                    *table_size = length;", "                break;",
    "                hr = read_table_fragment(stream_desc->stream, tag, offset, length, prefix,\n" +
    "                        table_data, table_context, table_size);\n")
    .replace("HRESULT opentype_try_get_font_table(", "static HRESULT read_font_table(")
    .replace("UINT32 *table_size, BOOL *found)", "UINT32 *table_size, BOOL *found, UINT32 prefix)")
    .replace("                table_offset = GET_BE_DWORD(ttc_header->offsets[stream_desc->face_index]);\n                hr =",
      "                if (SUCCEEDED(hr = read_ttc_offset(stream_desc, ttc_header, &table_offset)))\n                    hr =");
  return text.slice(0, start) + source(local("metadata-tables.inc")) + "\n" + table +
    withFontStream(text.slice(end))
      // Format detection only asks if the table is present. Keep the full
      // stream for the bitmap-format readers and public TryGetFontTable.
      .replace("opentype_has_font_table(IDWriteFontFace5 *fontface,", "opentype_has_font_table(const struct file_stream_desc *desc,")
      .replaceAll("opentype_has_font_table(fontface,", "opentype_has_font_table(desc,")
      .replace("IDWriteFontFace5_TryGetFontTable(fontface, tag, &data, &size, &context, &exists);",
        "read_font_table(desc, tag, &data, &context, &size, &exists, TABLE_PRESENCE_ONLY);")
      .replace("IDWriteFontFace5_ReleaseFontTable(fontface, context);",
        "IDWriteFontFileStream_ReleaseFileFragment(desc->stream, context);")
      .replace("opentype_get_font_table(&stream_desc, MS_COLR_TAG, &colr);",
        "read_table_prefix(&stream_desc, MS_COLR_TAG, &colr, sizeof(*colr_header));")
      .replaceAll("opentype_get_font_table(stream_desc, MS_POST_TAG, &post);",
        "read_table_prefix(stream_desc, MS_POST_TAG, &post, sizeof(struct tt_post));")
      .replace("opentype_get_font_table(stream_desc, MS_CMAP_TAG, &cmap);",
        "read_cmap_directory(stream_desc, &cmap);")
      .replace("opentype_get_font_table(stream_desc, MS_COLR_TAG, &colr);",
        "read_table_prefix(stream_desc, MS_COLR_TAG, &colr, sizeof(struct colr_header));")
      .replace("opentype_get_font_table(stream_desc, MS_CPAL_TAG, &cpal);",
        "read_table_prefix(stream_desc, MS_CPAL_TAG, &cpal, 1);");
}

function adapt(name, text) {
  if (name === "freetype") return rasterizer(text);
  if (name === "gdiinterop") return gdi(text);
  // Static faces have no fvar table. Reuse Wine's synthesis of missing
  // standard axes for them as well as for variable faces.
  if (name === "opentype") {
    text = metadataTables(text);
    const start = indexOf(text, "HRESULT opentype_get_font_var_axis(");
    return text.slice(0, start) + text.slice(start)
      .replace("if (!(header = table_read_ensure(&fvar, 0, sizeof(*header)))) goto done;", [
        "if (!(header = table_read_ensure(&fvar, 0, sizeof(*header))))",
        "    {",
        "        count = 0;",
        "        goto allocate_axes;",
        "    }",
      ].join("\n"))
      .replace("    if (!(*axis = calloc(count + 4,", "allocate_axes:\n$&");
  }
  text = xaml(name, text);
  if (name === "main") text = serializeFontDiscovery(text);
  if (name === "font") text = localStreams(text);
  // Guest critical sections have no Wine debug records. The registry
  // provider accepts KEY_READ, not the combination with GENERIC_READ.
  return text.replace(/^.*DebugInfo->Spare.*$/gm, "")
    .replaceAll("RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO", "0")
    .replace("GENERIC_READ | KEY_QUERY_VALUE", "KEY_READ")
    .replace("if (CompareFileTime(&timestamp", "if (!factory->system_set.entries || CompareFileTime(&timestamp");
}

const wineUnits = "main font layout analyzer opentype format gdiinterop shape bidi bracket direction linebreak mirror scripts shapers/arabic shapers/arabic_table freetype".split(" ");
const ftUnits = ("base/ftbase base/ftinit base/ftsystem base/ftdebug base/ftglyph base/ftbitmap base/ftmm base/ftbbox " +
  "truetype sfnt smooth raster cff psaux psnames pshinter autofit gzip/ftgzip").split(" ");

export function buildFullDwrite(zig, wine, work, out, {i386=false}={}) {
  const dir = join(work, i386 ? "directwrite32" : "directwrite");
  const dw = join(wine, "dlls/dwrite");
  const ft = join(wine, "../freetype");
  const objects = [];
  const run = (...args) => runCommand([zig, ...args], dir);
  function compile(path, name, ...args) {
    run("cc", "-target", i386 ? "x86-windows-gnu" : "x86_64-windows-gnu", "-ffreestanding", "-fno-builtin",
      "-fno-stack-protector", "-O2", "-I.", "-I" + join(ft, "include"), ...args, "-c", path, "-o", name + ".obj");
    objects.push(name + ".obj");
  }
  mkdirSync(join(dir, "wine"), {recursive:true});
  mkdirSync(join(dir, "freetype/config"), {recursive:true});
  for (const header of ["debug.h", "unixlib.h"]) copyFileSync(local(header), join(dir, "wine", header));
  for (const header of ["list.h", "rbtree.h"]) copyFileSync(join(wine, "include/wine", header), join(dir, "wine", header));
  writeFileSync(join(dir, "dwrite_private.h"), withFontStream(source(join(dw, "dwrite_private.h")))
    .replace("IDWriteTextFormat3 IDWriteTextFormat3_iface;", "$&\n    IUnknown locale_iface;"));
  copyFileSync(local("axes.h"), join(dir, "axes.h"));
  const modules = "freetype/config/ftmodule.h";
  writeFileSync(join(dir, modules), source(join(ft, "include", modules)).split("\n")
    .filter(line => !line.includes("FT_USE_MODULE") || /autofit| tt_| cff_| ps| sfnt_|smooth_renderer|raster1_renderer/.test(line))
    .join("\n"));
  for (const unit of wineUnits) {
    const name = basename(unit);
    writeFileSync(join(dir, name + ".c"), adapt(name, source(join(dw, unit + ".c"))));
    compile(name + ".c", name, "-include", local("pre.h"), "-I" + dw);
  }
  compile(local("port.c"), "port");
  for (const unit of ftUnits) {
    const path = unit.includes("/") ? unit : unit + "/" + unit;
    compile(join(ft, "src", path + ".c"), "ft_" + basename(unit), "-DFT2_BUILD_LIBRARY", "-DFT_CONFIG_OPTION_DISABLE_STREAM_SUPPORT");
  }
  mkdirSync(out, {recursive:true});
  if (i386) {
    // Compile the actual COM vtables and callbacks for PE32. Only the
    // standard compiler helpers differ from the AMD64 build.
    const signal=readText(join(wine,"dlls/ntdll/signal_i386.c"));
    const start=indexOf(signal,"__ASM_GLOBAL_FUNC( _chkstk,");
    writeFileSync(join(dir,"stack32.inc"),
      signal.slice(start,indexOf(signal,'"ret" )',start)+7).replace("_chkstk","_alloca"));
    compile(local("runtime32.c"), "runtime32", "-I"+join(wine,"libs/compiler-rt/lib/builtins"));
    run("lld-link", "/machine:x86", "/dll", "/entry:DllMain", "/nodefaultlib", "/dynamicbase",
      "/safeseh:no", "/base:0x67a00000", "/out:dwrite.dll", "/export:DWriteCreateFactory=_DWriteCreateFactory@12,@1",
      ...objects, ...["i386-kernel32","i386-gdi32","graphics-user32","i386-advapi32","i386-msvcrt"]
        .map(name=>"../"+name+".lib"));
    copyFileSync(join(dir, "dwrite.dll"), join(out, "i386-dwrite.dll"));
    return;
  }
  run("lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib", "/dynamicbase",
    "/out:dwrite.dll", "/def:../dwrite.def", "/alternatename:___chkstk_ms=__chkstk",
    "/alternatename:__intrinsic_setjmpex=__intrinsic_setjmp", ...objects,
    ...["kernel32","gdi32","user32","ntdll","advapi32","ucrtbase","kernelbase"].map(name => "../"+name+".lib"));
  copyFileSync(join(dir, "dwrite.dll"), join(out, "dwrite.dll"));
  copyFileSync(join(ft, "docs/FTL.TXT"), join(out, "FTL.TXT"));
}

function body(text, method, file) {
  const start = indexOf(text, "static HRESULT WINAPI " + method + "(");
  const brace = indexOf(text, "\n{", start) + 2;
  return text.slice(0, brace) + "\n" + source(local(file)) + text.slice(indexOf(text, "\n}", brace));
}

function xaml(name, text) {
  if (["main","font","analyzer","layout"].includes(name))
    text = text.replace('#include "dwrite_private.h"', '$&\n#include "axes.h"');
  if (name === "analyzer") {
    text = body(text, "fontfallbackbuilder_AddMappings", "mappings.inc");
    text = body(text, "fontfallback1_MapCharacters", "map.inc");
    return text.replace("static HRESULT WINAPI dwritetextanalyzer_QueryInterface",
        source(local("reading.inc")) + "\n$&")
      .replace("if (IsEqualIID(riid, &IID_IDWriteTextAnalyzer2)", [
        "if (IsEqualIID(riid, &reading_iid))",
        "    {",
        "        *obj = &reading_interface;",
        "        IUnknown_AddRef(&reading_interface);",
        "        return S_OK;",
        "    }",
        "    $&",
      ].join("\n"))
      // Keep Wine's locale and glyph checks. A Windows font collection usually
      // has Malgun Gothic and Segoe, and may have no Noto families at all.
      .replaceAll('L"Noto Sans CJK KR"', 'L"Malgun Gothic, Noto Sans KR, Noto Sans CJK KR, Yu Gothic, Meiryo, MS Gothic"')
      .replaceAll('L"Noto Sans CJK JP"', 'L"Yu Gothic, Meiryo, MS Gothic, Noto Sans JP, Noto Sans CJK JP"')
      .replace("system_fallback_config[] =\n{", [
        "$&",
        '    { "FFFD", L"Segoe UI, Tahoma, Malgun Gothic, Noto Sans" },',
        '    { "1F000-1F7FF, 1F900-1FAFF", L"Segoe UI Emoji, Segoe UI Symbol, Noto Color Emoji" },',
      ].join("\n"));
  }
  if (name === "format") return text
    .replace("static HRESULT WINAPI dwritetextformat_QueryInterface", source(local("locale.inc")) + "\n$&")
    .replace("object->IDWriteTextFormat3_iface.lpVtbl = &dwritetextformatvtbl;", "$&\n    object->locale_iface.lpVtbl = &locale_vtbl.base;")
    .replace("if (IsEqualIID(riid, &IID_IDWriteTextFormat3)", [
      "if (IsEqualIID(riid, &locale_iid))",
      "    {",
      "        *obj = &impl_from_IDWriteTextFormat3(iface)->locale_iface;",
      "        IDWriteTextFormat3_AddRef(iface);",
      "        return S_OK;",
      "    }",
      "    $&",
    ].join("\n"));
  if (name === "main") {
    const start = indexOf(text, "static HRESULT WINAPI dwritefactory6_CreateTextFormat");
    const end = indexOf(text, "static HRESULT WINAPI dwritefactory7_GetSystemFontSet", start);
    return text.slice(0,start) + text.slice(start,end)
      .replace('if (axis_values)\n        FIXME("Axis values are ignored.\\n");',
        "struct face_selection axes = {DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL};\n    if (FAILED(hr = select_axes(&axes, axis_values, num_axis))) return hr;")
      .replace("DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,\n            DWRITE_FONT_STRETCH_NORMAL,", "axes.weight, axes.style, axes.width,")
      .replace("IDWriteFontCollection_Release(collection);", [
        "$&",
        "    if (SUCCEEDED(hr) && FAILED(hr = IDWriteTextFormat3_SetFontAxisValues(*format, axis_values, num_axis)))",
        "    {",
        "        IDWriteTextFormat3_Release(*format);",
        "        *format = NULL;",
        "    }",
      ].join("\n")) + text.slice(end);
  }
  if (name === "layout") return layout(text);
  if (name === "font") {
    // Wine's font-face cache takes the face lock even for hits. Within a
    // run every glyph uses the same face, size and matrix. An empty glyph
    // contributes no bounds or pixels, regardless of the baseline origin.
    const measure = "        dwrite_fontface_get_glyph_bbox(analysis->run.fontFace, &glyph_bitmap);";
    const render = measure + "\n\n        if (IsRectEmpty(bbox))\n            continue;";
    if (text.split(measure).length !== 3 || !text.includes(render))
      throw Error("Unexpected Wine glyph run bounds or raster loop");
    text = text.replace(render, measure).replaceAll(measure, [
      "$&",
      "        if (bbox->left >= bbox->right || bbox->top >= bbox->bottom)",
      "        {",
      "            while (i + 1 < analysis->run.glyphCount && analysis->run.glyphIndices[i + 1] == glyph_bitmap.glyph)",
      "                ++i;",
      "            continue;",
      "        }",
    ].join("\n"));
    text = body(text, "dwritefontfamily2_GetMatchingFonts", "family-match.inc");
    text = body(text, "dwritefontcollection2_GetMatchingFonts", "collection-match.inc");
    text = body(text, "dwritefontset1_GetFontFaceReference", "set-reference.inc");
    text = body(text, "dwritefontset1_CreateFontFace", "set-face.inc");
    text = replaceBlock(text, "static HRESULT WINAPI dwritefontset_FindFontFaceReference",
      "static HRESULT WINAPI dwritefontset_GetPropertyValues_2", source(local("set-lookup.inc")));
    return replaceBlock(text, "static UINT32 WINAPI dwritefontface5_GetFontAxisValueCount",
      "static BOOL WINAPI dwritefontface5_HasVariations", source(local("face-axes.inc")));
  }
  return text;
}

function layout(text) {
  text = replaceBlock(text, "static HRESULT WINAPI dwritetextlayout4_SetFontAxisValues",
    "static DWRITE_AUTOMATIC_FONT_AXES WINAPI dwritetextlayout4_GetAutomaticFontAxes", source(local("range-methods.inc")));
  const split = indexOf(text, "static BOOL is_same_layout_attrvalue");
  const ranges = text.slice(split);
  const runs = text.slice(0, split).replaceAll("range->weight", "range_selection(range).weight")
    .replaceAll("range->style", "range_selection(range).style").replaceAll("range->stretch", "range_selection(range).width");
  return (runs + ranges)
    .replace("struct layout_range_attr_value {", source(local("range-axes.inc")) + "\n$&")
    .replace("LAYOUT_RANGE_ATTR_LOCALE,", "LAYOUT_RANGE_ATTR_AXES,\n    $&")
    .replace("const WCHAR *fontfamily;", "struct range_axes *axes;\n        $&")
    .replace("WCHAR locale[LOCALE_NAME_MAX_LENGTH];", "$&\n    struct range_axes *axes;")
    .replace(/(struct layout_range\s*\{[^}]*\};)/, [
      "$1",
      "static struct face_selection range_selection(const struct layout_range *range)",
      "{",
      "    struct face_selection axes = {range->weight, range->stretch, range->style};",
      "    if (range->axes) select_axes(&axes, range->axes->values, range->axes->count);",
      "    return axes;",
      "}",
    ].join("\n"))
    .replace("return range->weight == value->u.weight;", "$&\n    case LAYOUT_RANGE_ATTR_AXES:\n        return equal_axes(range->axes, value->u.axes);")
    .replace("return left->weight == right->weight &&", "$& equal_axes(left->axes, right->axes) &&")
    .replace("wcscpy(range->locale, layout->format.locale);", [
      "$&",
      "        if (layout->format.axis_values_count && !(range->axes = copy_axes(layout->format.axis_values, layout->format.axis_values_count)))",
      "        {",
      "            if (range->collection) IDWriteFontCollection_Release(range->collection);",
      "            free(range->fontfamily); free(range); return NULL;",
      "        }",
    ].join("\n"))
    .replace("/* update refcounts */", "if (range->axes) InterlockedIncrement(&range->axes->refs);\n        $&")
    .replace("        free(range->fontfamily);\n", "        release_axes(range->axes);\n        free(range->fontfamily);\n")
    .replace("case LAYOUT_RANGE_ATTR_LOCALE:\n        changed", [
      "case LAYOUT_RANGE_ATTR_AXES:",
      "        changed = !equal_axes(dest->axes, value->u.axes);",
      "        if (changed)",
      "        {",
      "            release_axes(dest->axes);",
      "            dest->axes = value->u.axes;",
      "            if (dest->axes) InterlockedIncrement(&dest->axes->refs);",
      "        }",
      "        break;",
      "    $&",
    ].join("\n"))
    .replace("case LAYOUT_RANGE_ATTR_LOCALE:\n    case LAYOUT_RANGE_ATTR_FONTFAMILY:", "case LAYOUT_RANGE_ATTR_AXES:\n    $&")
    .replace("layout->format.automatic_axes = IDWriteTextFormat3_GetAutomaticFontAxes(format3);", [
      "$&",
      "        UINT32 count = IDWriteTextFormat3_GetFontAxisValueCount(format3);",
      "        if (count)",
      "        {",
      "            DWRITE_FONT_AXIS_VALUE *axes = calloc(count, sizeof(*axes));",
      "            hr = axes ? IDWriteTextFormat3_GetFontAxisValues(format3, axes, count) : E_OUTOFMEMORY;",
      "            if (FAILED(hr)) { free(axes); IDWriteTextFormat3_Release(format3); return hr; }",
      "            layout->format.axis_values = axes;",
      "            layout->format.axis_values_count = count;",
      "        }",
    ].join("\n"));
}
