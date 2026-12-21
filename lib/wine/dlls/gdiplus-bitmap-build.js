import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function prepareGdiplusBitmap(wine, work, wineFunction) {
  const path = join(wine, "dlls/gdiplus/image.c");
  const source = readText(path);
  const privatePath = join(wine, "dlls/gdiplus/gdiplus_private.h");
  const layouts = readText(privatePath);
  writeFileSync(join(work, "wine-gdiplus-api.inc"),
    `#include "${join(wine, "include/gdiplus.h").replaceAll("\\", "/")}"\n`);
  const section = (text, begin, end) => {
    const start = indexOf(text, begin);
    return text.slice(start, indexOf(text, end, start));
  };
  function replace(text, original, replacement) {
    const start = indexOf(text, original);
    return text.slice(0, start) + replacement + text.slice(start + original.length);
  }
  writeFileSync(join(work, "wine-gdiplus-layout.inc"), [
    // Access the existing png_image decoder between begin_read and finish_read.
    section(readText(join(wine,"libs/png/pngpriv.h")),"typedef struct png_control\n{",
      "/* Return the pointer to the jmp_buf"),
    section(layouts, "#define PIXELFORMATBPP(", "\n"),
    section(layouts, "struct GpMatrix{", "struct GpPathGradient{"),
    section(layouts, "#define GP_DEFAULT_PENSTYLE", "\n"),
    section(layouts, "struct GpPath{", "struct GpPathIterator{"),
    section(layouts, "struct GpCustomLineCap{", "struct GpAdjustableArrowCap{"),
    section(layouts, "struct GpLineGradient{", "struct GpTexture{"),
    section(layouts, "struct color_key{", "extern const struct GpStringFormat"),
    section(layouts, "struct GpFontCollection{", "/* internal use */"),
    section(layouts, "struct GpImage{", "#define EmfPlusObjectTableSize"),
    section(layouts, "struct GpBitmap{", "struct GpCachedBitmap{"),
    section(layouts, "struct GpStringFormat{", "extern void init_generic_string_formats("),
    wineFunction(privatePath, "image_lock"),
    wineFunction(privatePath, "image_unlock"),
  ].join("\n"));
  const formats = join(wine, "dlls/gdiplus/stringformat.c");
  const formatSource = readText(formats);
  const startup = join(wine, "dlls/gdiplus/gdiplus.c");
  const lifecycle=wineFunction(startup,"DllMain");
  const fontPath=join(wine,"dlls/gdiplus/font.c");
  const fontSource=readText(fontPath);
  writeFileSync(join(work, "wine-gdiplus-startup.inc"), [
    formatSource.slice(0, indexOf(formatSource, "#include")),
    section(formatSource, "const GpStringFormat default_drawstring_format", "void init_generic_string_formats("),
    ...["init_generic_string_formats", "free_generic_string_formats", "GdipGetStringFormatFlags",
      "GdipStringFormatGetGenericDefault", "GdipStringFormatGetGenericTypographic"]
      .map(name => wineFunction(formats, name)),
    ...["NotificationHook", "NotificationUnhook", "GdiplusStartup", "GdiplusShutdown_wrapper"]
      .map(name => wineFunction(startup, name)),
    "static GpFontCollection installedFontCollection;",
    wineFunction(fontPath,"free_installed_fonts").replace("installedFontCollection.allocated = 0;",
      "installedFontCollection.allocated = installedFontCollection.count = 0;"),
    lifecycle,
  ].join("\n"));
  const graphics=join(wine,"dlls/gdiplus/graphics.c");
  const methods=(file,names)=>names.split(" ").map(name=>wineFunction(join(wine,"dlls/gdiplus/"+file+".c"),name));
  // The GDI snapshot already contains each family’s design metrics. Avoid
  // re-opening an entire font for every name in the installed collection.
  const addFont=section(fontSource,"static INT CALLBACK add_font_proc(",
    "static INT CALLBACK add_vert_font_proc(");
  const addDefinition=addFont.slice(addFont.lastIndexOf("static INT CALLBACK add_font_proc("));
  writeFileSync(join(work,"wine-gdiplus-fonts.inc"),[
    ...methods("font","GdipGetCellAscent GdipGetCellDescent GdipGetEmHeight GdipGetLineSpacing GdipGetFontCollectionFamilyCount font_has_style_proc"),
    wineFunction(fontPath,"GdipGetFontCollectionFamilyList")
      .replace("if (!(fontCollection && gpfamilies && numFound))",
               "if (numSought<0 || (SIZE_T)numSought>SIZE_MAX/sizeof(*gpfamilies) || !(fontCollection && gpfamilies && numFound))"),
    wineFunction(fontPath,"GdipIsStyleAvailable").replace("EnumFontFamiliesW(","EnumFontsW("),
    section(fontSource,"struct add_font_param\n{","static INT CALLBACK add_font_proc("),
    addDefinition.slice(0,indexOf(addDefinition,"    hfont = CreateFontIndirectW"))
      .replace("    HFONT hfont, old_hfont;","").replace("    struct font_metrics fm;","")
      .replace("memcpy(new_family_list,", "if (fonts->count) memcpy(new_family_list,")
      .replaceAll("wcsicmp(","compare_family("),
    "    set_family_metrics(family,(const NEWTEXTMETRICW *)ntm);",
    addDefinition.slice(indexOf(addDefinition,"    family->VerticalFamilyName"))
      .replace("lstrcpyW(family->FamilyName, lfw->lfFaceName);","lstrcpynW(family->FamilyName,lfw->lfFaceName,LF_FACESIZE);"),
    wineFunction(fontPath,"add_vert_font_proc").replaceAll("wcsicmp(","compare_family(")
      .replace("lstrcpyW(family->VerticalFamilyName, lfw->lfFaceName);",
        "lstrcpynW(family->VerticalFamilyName,lfw->lfFaceName,LF_FACESIZE);"),
    wineFunction(fontPath,"GdipNewInstalledFontCollection")
      .replaceAll("EnterCriticalSection(","AcquireSRWLockExclusive(")
      .replaceAll("LeaveCriticalSection(","ReleaseSRWLockExclusive(")
      .replace("struct add_font_param param;","struct add_font_param param = {.stat=GenericError};")
      .replace("LOGFONTW lfw;","LOGFONTW lfw={0};"),
  ].join("\n"));
  // GdipGetLogFontW supplies its own world-to-device matrix and never
  // requests the second graphics transform used by Wine's text renderer.
  writeFileSync(join(work,"wine-gdiplus-logfont.inc"),[
    wineFunction(graphics,"get_log_fontW")
      .replaceAll(/lstrcpyW\(lf->lfFaceName, ([^)]+)\)/g,"lstrcpynW(lf->lfFaceName, $1, LF_FACESIZE)"),
    replace(wineFunction(graphics,"transform_properties"),
      "    if (graphics_transform)\n        gdip_transform_points(graphics, WineCoordinateSpaceGdiDevice, CoordinateSpaceWorld, pt, 3);","")
      .replaceAll("hypotf(","path_hypot("),
    wineFunction(fontPath,"GdipGetLogFontW")
      .replaceAll("gdip_round(","matrix_round(")
      .replace("angle / M_PI","angle / 3.14159265358979323846"),
    wineFunction(fontPath,"GdipGetLogFontA"),
  ].join("\n"));
  const hdc=wineFunction(graphics,"GdipCreateFromHDC2");
  const fromImage=wineFunction(graphics,"graphics_from_image");
  const bounds=name=>{
    const source=wineFunction(path,name);
    return source.slice(0,indexOf(source,"    if(image->type == ImageTypeMetafile)"))+
      source.slice(indexOf(source,"else if(image->type == ImageTypeBitmap)")+5);
  };
  writeFileSync(join(work,"wine-gdiplus-decode.inc"),[
    bounds("GdipGetImageBounds"),bounds("GdipGetImageDimension"),
    ...methods("image","GdipBitmapGetPixel GdipBitmapSetPixel GdipGetImagePixelFormat GdipGetImageRawFormat GdipGetImageType"),
    ...methods("image","GdipGetImageHorizontalResolution GdipGetImageVerticalResolution")
      .map(fn=>replace(fn,"(image->type == ImageTypeMetafile) && !((GpMetafile*)image)->hemf","image->type != ImageTypeBitmap")),
    ...methods("image","GdipCreateBitmapFromStream GdipCreateBitmapFromStreamICM GdipLoadImageFromStreamICM GdipLoadImageFromFileICM GdipCreateBitmapFromFileICM"),
  ].join("\n"));
  // Only HDCs and bitmaps can create a graphics context in this driver.
  // Keep Wine's validation, normalization and state changes, omitting only
  // the EMF+ recording operation for metafile-backed graphics.
  const graphicsSetter=fn=>{
    const record=indexOf(fn,"    if (is_metafile_graphics(");
    return fn.slice(0,record)+fn.slice(indexOf(fn,"    graphics->",record));
  };
  // Reuse Wine's stack for both saved graphics states and plain containers.
  // The compact clip has no cached GDI transform to invalidate.
  writeFileSync(join(work,"wine-gdiplus-state.inc"),[
    section(readText(graphics),"typedef enum GraphicsContainerType","static GpStatus init_container("),
    ...methods("graphics","init_container delete_container"),
    wineFunction(graphics,"restore_container").replace("    invalidate_clip(graphics);",""),
    ...methods("graphics","begin_container end_container").map(fn=>{
      const start=indexOf(fn,"    if (is_metafile_graphics(");
      return fn.slice(0,start)+fn.slice(indexOf(fn,"    return Ok;",start));
    }),
    ...methods("graphics","GdipBeginContainer2 GdipEndContainer GdipSaveGraphics GdipRestoreGraphics"),
    ...methods("graphics","GdipGetClipBounds GdipGetClipBoundsI").map(fn=>fn.replaceAll("gdip_round(","matrix_round(")),
    ...methods("region","GdipGetRegionBoundsI GdipIsEmptyRegion").map(fn=>fn.replaceAll("gdip_round(","matrix_round(")),
    wineFunction(join(wine,"dlls/gdiplus/region.c"),"GdipIsInfiniteRegion")
      .replace("region->node.type == RegionDataInfiniteRect","!region->handle && !region->path"),
  ].join("\n"));
  // apply_image_attributes operates on straight-alpha ARGB. The guest
  // decoder materializes pixels directly, without a WIC color transform.
  const apply=wineFunction(graphics,"apply_image_attributes");
  const colors=section(apply,"    if (attributes->colormatrices[type].enabled ||",
    "    if (attributes->gamma_enabled[type] ||");
  writeFileSync(join(work,"wine-gdiplus-graphics.inc"),[
    ...methods("gdiplus","units_to_pixels pixels_to_units"),
    ...methods("font","GdipCloneFontFamily GdipDeleteFontFamily GdipGetFamilyName GdipDeleteFont GdipCreateFontFromLogfontA GdipCreateFontFromDC get_font_size GdipGetFontSize GdipGetFontUnit GdipGetFamily get_font_style GdipGetFontStyle"),
    ...methods("font","GdipGetGenericFontFamilyMonospace GdipGetGenericFontFamilySansSerif GdipGetGenericFontFamilySerif"),
    ...methods("matrix","GdipSetMatrixElements"),
    ...methods("stringformat","GdipCreateStringFormat GdipCloneStringFormat GdipDeleteStringFormat "+
      "GdipGetStringFormatAlign GdipGetStringFormatLineAlign GdipGetStringFormatHotkeyPrefix GdipGetStringFormatTrimming "+
      "GdipSetStringFormatAlign GdipSetStringFormatLineAlign GdipSetStringFormatHotkeyPrefix GdipSetStringFormatFlags "+
      "GdipSetStringFormatTrimming"),
    ...methods("imageattributes","GdipCreateImageAttributes GdipDisposeImageAttributes GdipSetImageAttributesWrapMode"),
    ...methods("imageattributes","is_valid_ColorAdjustType GdipSetImageAttributesColorMatrix"),
    // blend_colors has a forward declaration earlier in graphics.c.
    section(readText(graphics),"static ARGB blend_colors(ARGB start, ARGB end, REAL position)\n{",
      "static ARGB blend_line_gradient(").replaceAll("gdip_round(","matrix_round("),
    wineFunction(graphics,"sample_bitmap_pixel"),
    wineFunction(graphics,"resample_bitmap_pixel")
      .replaceAll("floorf(","gp_sample_floor(").replaceAll("ceilf(","gp_sample_ceil("),
    wineFunction(graphics,"round_color_matrix").replace("gdip_round(", "matrix_round("),
    wineFunction(graphics,"transform_color")
      .replace("int val[5], res[4];","INT64 val[5], res[4];")
      .replace("(a << 24)","((ARGB)a << 24)"),
    wineFunction(graphics,"color_is_gray"),
    `static PixelFormat apply_color_matrix(const GpImageAttributes *attributes, BYTE *data,
        UINT width, UINT height, INT stride, ColorAdjustType type, PixelFormat fmt)
    {
        UINT x,y;
    ${colors}
        return fmt;
    }`,
    ...methods("brush","GdipCreateSolidFill GdipGetSolidFillColor GdipSetSolidFillColor"),
    ...methods("customlinecap","GdipDeleteCustomLineCap"),
    ...methods("pen","GdipDeletePen GdipGetPenColor GdipGetPenUnit GdipGetPenWidth GdipGetPenBrushFill "+
      "GdipSetPenColor GdipSetPenWidth gdip_to_gdi_dash gdip_to_gdi_join "+
      "GdipGetPenDashArray GdipGetPenDashCap197819 GdipGetPenDashCount GdipGetPenDashOffset "+
      "GdipGetPenDashStyle GdipGetPenEndCap GdipGetPenLineJoin GdipGetPenMiterLimit GdipGetPenMode "+
      "GdipGetPenStartCap GdipSetPenDashCap197819 GdipSetPenDashOffset GdipSetPenDashStyle "+
      "GdipSetPenEndCap GdipSetPenLineCap197819 GdipSetPenLineJoin GdipSetPenMiterLimit "+
      "GdipSetPenMode GdipSetPenStartCap"),
    methods("pen","GdipSetPenDashArray")[0]
      .replace("if(count <= 0)", "if(count <= 0 || (UINT)count > INT_MAX / sizeof(REAL))")
      .replace("if(dash[i] <= 0.0)", "if(!(dash[i] > 0.0) || !__builtin_isfinite(dash[i]))"),
    methods("pen","GdipCreatePen2")[0]
      .replace("GdipCloneBrush(brush, &clone_brush);",
        "GpStatus status=GdipCloneBrush(brush, &clone_brush);\n    if (status!=Ok) { free(gp_pen); return status; }"),
    methods("pen","GdipCreatePen1")[0]
      .replace("    GdipCreateSolidFill(color, (GpSolidFill **)(&brush));",
        "    status=GdipCreateSolidFill(color, (GpSolidFill **)(&brush));\n    if (status!=Ok) return status;"),
    bounds("GdipGetImageWidth"),bounds("GdipGetImageHeight"),
    ...methods("image","blend_argb_no_bkgnd_alpha GdipCreateHBITMAPFromBitmap"),
    ...methods("image","GdipGetImagePalette GdipSetImagePalette GdipGetImagePaletteSize get_16bpp_format GdipImageForceValidation"),
    wineFunction(path,"GdipCreateHICONFromBitmap")
      // CreateBitmap uses word-padded masks. A set bit denotes transparency.
      .replace("((lockeddata.Width+31)/32)*4", "((lockeddata.Width+15)/16)*2")
      .replace(" >= 128)", " < 128)")
      .replace("    stat = GdipBitmapLockBits(", "    *hicon = NULL;\n    stat = GdipBitmapLockBits(")
      .replace("        bitssize = (andstride + xorstride) * lockeddata.Height;",
        `        if (lockeddata.Height > MAXDWORD / (andstride + xorstride)) {
            GdipBitmapUnlockBits(bitmap, &lockeddata);
            return OutOfMemory;
        }
        bitssize = (andstride + xorstride) * lockeddata.Height;`)
      .replace("lockeddata.Stride * y", "lockeddata.Stride * (INT)y")
      .replace(/CreateIcon\(NULL,[\s\S]+?andbits, xorbits\);/,
        "make_color_icon(lockeddata.Width, lockeddata.Height, andbits, xorbits);\n            if (!*hicon) stat = GenericError;"),
    wineFunction(path,"GdipCreateBitmapFromHICON")
      .replace("!GetIconInfo(", "!get_icon_planes(").replace("abs(bm.bmHeight)", "__builtin_abs(bm.bmHeight)")
      .replace("ImageLockModeWrite, PixelFormat32bppARGB", "ImageLockModeWrite, PixelFormat32bppPARGB")
      .replace(/if \(!screendc \|\| \(\(color_scanlines[\s\S]*?ERROR_INVALID_PARAMETER\)\)/,
        "if (!screendc || color_scanlines != height || mask_scanlines != height)")
      .replace("    src = (DWORD*)bits;", "    if (!color_has_alpha(&lockeddata)) {\n    src = (DWORD*)bits;")
      .replace("if (src_value)", "if (src_value & 0x00ffffff)")
      .replace("    free(bits);\n\n    GdipBitmapUnlockBits", "    }\n    free(bits);\n\n    GdipBitmapUnlockBits"),
    wineFunction(path,"GdipCreateBitmapFromGdiDib")
      .replace("    height = abs(info->bmiHeader.biHeight);", `    if (info->bmiHeader.biWidth <= 0 || !info->bmiHeader.biBitCount ||
        info->bmiHeader.biWidth > (INT_MAX - 31) / info->bmiHeader.biBitCount ||
        !info->bmiHeader.biHeight || info->bmiHeader.biHeight == INT_MIN)
        return InvalidParameter;
    height = __builtin_abs(info->bmiHeader.biHeight);`)
      .replace("    scan0 = bits;", "    if (height > INT_MAX / stride) return InvalidParameter;\n    scan0 = bits;"),
    wineFunction(path,"GdipCreateBitmapFromHBITMAP")
      .replace("char bmibuf[FIELD_OFFSET(BITMAPINFO, bmiColors[256])];",
               "DWORD bmibuf[FIELD_OFFSET(BITMAPINFO, bmiColors[256]) / sizeof(DWORD)] = {0};")
      .replace("    if(!hbm || !bitmap)", "    if (bitmap) *bitmap = NULL;\n    if(!hbm || !bitmap)")
      .replace("            GetDIBits(hdc, hbm, 0, 0, NULL, pbmi, DIB_RGB_COLORS);",
               "            if (!hdc || !GetDIBits(hdc, hbm, 0, 0, NULL, pbmi, DIB_RGB_COLORS)) retval = GenericError;")
      .replace("abs(pbmi->bmiHeader.biHeight)", "__builtin_abs(pbmi->bmiHeader.biHeight)")
      .replace("            GetDIBits(hdc, hbm, 0, src_height, lockeddata.Scan0, pbmi, DIB_RGB_COLORS);",
               `            if (src_height != bm.bmHeight || pbmi->bmiHeader.biWidth != bm.bmWidth ||
                pbmi->bmiHeader.biBitCount != bm.bmBitsPixel ||
                GetDIBits(hdc, hbm, 0, src_height, lockeddata.Scan0, pbmi, DIB_RGB_COLORS) != src_height)
                retval = GenericError;`),
    wineFunction(graphics,"get_gdi_transform").replace("GetTransform(hdc, 0x204, &xform);",
      "if (!GetWorldTransform(hdc, &xform)) xform = (XFORM){1,0,0,1,0,0};"),
    // An HDC passed directly stays with its caller. Wine's HWND constructor
    // records the window and acquires a fresh guest DC for each drawing pass.
    replace(hdc, "WindowFromDC(hdc)", "NULL"),
    ...methods("graphics","GdipCreateFromHDC GdipCreateFromHWND GdipCreateFromHWNDICM"),fromImage,
    replace(wineFunction(path,"GdipGetImageGraphicsContext"),
      "stat = METAFILE_GetGraphicsContext((GpMetafile*)image, graphics);","stat = NotImplemented;"),
    ...methods("graphics","GdipGetDpiX GdipGetDpiY GdipGetPageScale GdipGetPageUnit GdipGetRenderingOrigin"),
    ...methods("font","GdipGetFontHeightGivenDPI GdipGetFontHeight"),
    ...methods("graphics","GdipGetCompositingMode GdipGetCompositingQuality GdipGetInterpolationMode GdipGetPixelOffsetMode GdipGetSmoothingMode GdipGetTextContrast GdipGetTextRenderingHint"),
    ...methods("graphics","GdipSetTextContrast"),
    ...methods("graphics","GdipSetCompositingMode GdipSetCompositingQuality GdipSetInterpolationMode "+
      "GdipSetPageScale GdipSetPageUnit GdipSetPixelOffsetMode GdipSetRenderingOrigin "+
      "GdipSetSmoothingMode GdipSetTextRenderingHint").map(graphicsSetter),
  ].join("\n"));
  // The I variants allocate an intermediate PointF array, including on
  // PE32. Validate its byte count before the Wine conversion loop.
  const points=fn=>fn.replace("{\n", "{\n    if (!points || count < 1 || (UINT)count > INT_MAX / sizeof(GpPointF)) return InvalidParameter;\n")
    .replaceAll("gdip_round(","matrix_round(");
  const rects=fn=>fn.replace("{\n", "{\n    if (!rects || count < 1 || (UINT)count > INT_MAX / sizeof(GpRectF)) return InvalidParameter;\n");
  const curves=readText(join(wine,"dlls/gdiplus/graphicspath.c"));
  const pathMath=fn=>fn.replaceAll("hypotf(","path_hypot(").replaceAll("sqrtf(","__builtin_elementwise_sqrt(")
    .replaceAll("fabs(","__builtin_fabs(").replaceAll("isfinite(","__builtin_isfinite(")
    .replaceAll("fmax(","max(").replaceAll("gdip_round(","matrix_round(");
  writeFileSync(join(work,"wine-gdiplus-path.inc"),[
    wineFunction(join(wine,"dlls/gdiplus/gdiplus_private.h"),"set_rect"),
    ...methods("matrix","matrix_multiply GdipCloneMatrix GdipCreateMatrix GdipCreateMatrix2 GdipDeleteMatrix "+
      "GdipGetMatrixElements GdipTransformMatrixPoints GdipTranslateMatrix GdipScaleMatrix GdipShearMatrix GdipMultiplyMatrix"),
    wineFunction(privatePath,"deg2rad").replace("M_PI","3.14159265358979323846"),
    ...methods("matrix","matrix_det GdipIsMatrixEqual GdipIsMatrixIdentity GdipIsMatrixInvertible "+
      "GdipRotateMatrix GdipInvertMatrix").map(pathMath),
    ...methods("matrix","GdipTransformMatrixPointsI").map(fn=>points(fn.replaceAll("pts","points"))),
    ...methods("graphics","GdipGetWorldTransform"),
    ...methods("graphics","GdipDrawImage GdipDrawImageI"),
    ...methods("graphics","GdipSetWorldTransform GdipTranslateWorldTransform GdipMultiplyWorldTransform "+
      "GdipResetWorldTransform GdipScaleWorldTransform GdipRotateWorldTransform").map(fn=>{
        const start=indexOf(fn,"    if (is_metafile_graphics(");
        return fn.slice(0,start)+fn.slice(indexOf(fn,"\n    }",start)+6);
      }),
    methods("graphicspath","extend_current_figure")[0]
      .replace("BYTE first_point_type", "if (!insert_index) path->newfigure = TRUE;\n    BYTE first_point_type"),
    ...methods("graphicspath","GdipCreatePath GdipDeletePath GdipResetPath "+
      "GdipGetPathFillMode GdipSetPathFillMode GdipStartPathFigure GdipClosePathFigure GdipClosePathFigures "+
      "GdipAddPathLine2 GdipAddPathLine GdipAddPathLineI GdipAddPathPolygon GdipGetPointCount"),
    ...methods("graphicspath","GdipCreatePath2 GdipCreatePath2I GdipAddPathLine2I GdipAddPathPolygonI "+
      "GdipGetPathPoints").map(points),
    points(methods("graphicspath","GdipGetPathPointsI")[0])
      .replace("for(i = 0;i < count;i++)","for(i = 0;i < path->pathdata.Count;i++)"),
    ...methods("graphicspath","GdipClonePath GdipAddPathRectangle GdipAddPathRectangleI"),
    ...methods("graphicspath","GdipAddPathRectangles GdipAddPathRectanglesI").map(rects),
    ...methods("graphics","GdipDrawRectangles GdipFillRectangles").map(fn=>
      fn.slice(0,indexOf(fn,"    if (is_metafile_graphics("))+fn.slice(indexOf(fn,"    status = GdipCreatePath("))),
    ...methods("graphics","GdipDrawRectanglesI GdipFillRectanglesI").map(rects),
    ...methods("graphics","GdipDrawRectangle GdipDrawRectangleI GdipFillRectangle GdipFillRectangleI"),
    wineFunction(join(wine,"dlls/gdiplus/graphicspath.c"),"GdipGetPathTypes")
      .replace("if(!path)","if(!path || !types)"),
    ...methods("graphics","GdipDrawLine GdipDrawLineI GdipDrawLines GdipDrawPolygon GdipFillPolygon "+
      "GdipFillPolygon2 GdipFillPolygon2I"),
    ...methods("graphics","GdipDrawLinesI GdipDrawPolygonI GdipFillPolygonI").map(points),
    ...methods("graphicspath","GdipAddPathBezier GdipAddPathBezierI GdipAddPathBeziers GdipGetPathLastPoint"),
    points(methods("graphicspath","GdipAddPathBeziersI")[0]),
    ...methods("graphics","GdipDrawBezier GdipDrawBezierI GdipDrawBeziers"),
    points(methods("graphics","GdipDrawBeziersI")[0]),
    pathMath(section(curves,"#define SQRT3", "/* GdipAddPath* helper")),
    ...methods("graphicspath","GdipGetPathWorldBounds GdipTransformPath").map(pathMath),
    pathMath(methods("graphicspath","GdipGetPathWorldBoundsI")[0])
      .replace("if(ret == Ok)", "if (ret == Ok && !bounds) return InvalidParameter;\n    if(ret == Ok)"),
    methods("graphicspath","GdipFlattenPath")[0].replace("/* Bezier curve */",
      "if (type != PathPointTypeBezier || i + 1 >= path->pathdata.Count ||\n"+
      "            (i + 2 >= path->pathdata.Count && !(path->pathdata.Types[i+1] & PathPointTypeCloseSubpath)))\n"+
      "        { free_path_list(list); return InvalidParameter; }"),
    // At large coordinates a short dash can round back to the same
    // location. Never keep appending outline nodes without advancing.
    replace(pathMath(section(curves,"static void add_bevel_point(", "GpStatus WINGDIPAPI GdipAddPathRectangle(")),
      "segment_pos += dash_pattern_scaled[dash_index] - dash_pos;",
      "REAL next = segment_pos + (dash_pattern_scaled[dash_index] - dash_pos);\n"+
      "                if (!(next > segment_pos)) break;\n                segment_pos = next;"),
  ].join("\n"));
  let lock = wineFunction(path, "GdipBitmapLockBits");
  lock = replace(lock, "    if(!lockeddata || !bitmap)",
    "    if(!lockeddata || !bitmap || !bitspp || bitspp > 64)");
  lock = replace(lock, "if(rect->X < 0 || rect->Y < 0 || (rect->X + rect->Width > bitmap->width) ||\n          (rect->Y + rect->Height > bitmap->height))",
    "if(rect->X < 0 || rect->Y < 0 || rect->Width <= 0 || rect->Height <= 0 ||\n" +
    "          rect->Width > bitmap->width - rect->X || rect->Height > bitmap->height - rect->Y)");
  lock = replace(lock, "    if(bitmap->lockmode)", `    INT source_bpp = PIXELFORMATBPP(bitmap->format);
    if ((source_bpp * act_rect.X) % 8 || act_rect.Width > (INT_MAX - 31) / bitspp ||
        ((flags & ImageLockModeUserInputBuf) &&
         !bitmap_span_valid(lockeddata->Stride, act_rect.Width, act_rect.Height, bitspp, lockeddata->Scan0)))
    {
        image_unlock(&bitmap->image);
        return InvalidParameter;
    }

    if(bitmap->lockmode)`);
  lock = replace(lock, "(bitspp / 8) * act_rect.X", "bitspp * act_rect.X / 8");
  lock = replace(lock, "        bitmap->bitmapbits = calloc(lockeddata->Stride, act_rect.Height);",
    "        if (lockeddata->Stride > INT_MAX / act_rect.Height)\n" +
    "        {\n            image_unlock(&bitmap->image);\n            return OutOfMemory;\n        }\n" +
    "        bitmap->bitmapbits = calloc(lockeddata->Stride, act_rect.Height);");

  let unlock = wineFunction(path, "GdipBitmapUnlockBits");
  unlock = replace(unlock, "    static BOOL fixme = FALSE;\n", "");
  const copy = indexOf(unlock, "    if (!fixme &&");
  const conversion = indexOf(unlock, "    /* FIXME: Pass src_palette", copy);
  unlock = unlock.slice(0, copy) + `    if (lockeddata->Width > bitmap->width - bitmap->lockx ||
        lockeddata->Height > bitmap->height - bitmap->locky ||
        !bitmap_span_valid(lockeddata->Stride, lockeddata->Width, lockeddata->Height,
                           PIXELFORMATBPP(lockeddata->PixelFormat), lockeddata->Scan0) ||
        (bitmap->bitmapbits && lockeddata->Scan0 != bitmap->bitmapbits))
    {
        image_unlock(&bitmap->image);
        return InvalidParameter;
    }

` + unlock.slice(conversion);

  let create = wineFunction(path, "GdipCreateBitmapFromScan0");
  create = replace(create, "    if (!bitmap) return InvalidParameter;",
    "    INT bpp = PIXELFORMATBPP(format);\n    if (!bitmap) return InvalidParameter;\n    *bitmap = NULL;");
  create = replace(create, "    if(width <= 0 || height <= 0 || (scan0 && (stride % 4))){",
    "    if(width <= 0 || height <= 0 || bpp <= 0 || bpp > 64 || width > (INT_MAX - 31) / bpp ||\n" +
    "       (scan0 && (stride % 4 || !bitmap_span_valid(stride, width, height, bpp, scan0)))){");
  create = replace(create, "        own_bits = bits = calloc(1, stride * height);",
    "        if (stride > INT_MAX / height) return OutOfMemory;\n        own_bits = bits = calloc(1, stride * height);");

  // These objects exclusively own memory-backed bitmaps. Win32 metafile and
  // WIC frame methods depend on providers outside this graphics capsule.
  let clone = wineFunction(path, "GdipCloneImage");
  const metafile = indexOf(clone, "    else if (image->type == ImageTypeMetafile");
  clone = clone.slice(0, metafile) + "    return InvalidParameter;\n}";
  let area = wineFunction(path, "GdipCloneBitmapArea");
  area = replace(area, "GpStatus WINGDIPAPI GdipCloneBitmapArea(REAL x, REAL y, REAL width, REAL height,",
    "GpStatus WINGDIPAPI GdipCloneBitmapAreaI(INT x, INT y, INT width, INT height,");
  // The original uses REAL coordinates. Keep integer bounds and row
  // offsets wide for the integer entry point, including negative strides.
  area = replace(area, "x + width > srcBitmap->width", "(INT64)x + width > srcBitmap->width");
  area = replace(area, "y + height > srcBitmap->height", "(INT64)y + height > srcBitmap->height");
  area = replace(area, "srcBitmap->stride * area.Y", "(INT_PTR)srcBitmap->stride * area.Y");
  area = replace(area, "PIXELFORMATBPP(srcBitmap->format) * area.X", "(INT_PTR)PIXELFORMATBPP(srcBitmap->format) * area.X");
  for (const name of ["x","y","width","height"])
    area = replace(area, `gdip_round(${name})`, name);
  area = replace(area, "        memcpy(&(*dstBitmap)->image.format,",
    "        (*dstBitmap)->image.xres = srcBitmap->image.xres;\n" +
    "        (*dstBitmap)->image.yres = srcBitmap->image.yres;\n" +
    "        memcpy(&(*dstBitmap)->image.format,");

  // Bitmap streams are decoded eagerly here. No decoder/encoder or WIC
  // metadata reader can be transferred by move_bitmap. Leave any future
  // WIC-backed image alone until its COM lifetime is supported.
  const transfer=wineFunction(path,"move_bitmap");
  const move=section(transfer,"static void move_bitmap","    assert(")+
    section(transfer,"    free(dst->bitmapbits);","    if (dst->metadata_reader)")+
    section(transfer,"    free(dst->prop_item);","    if (dst->image.decoder)")+
    transfer.slice(indexOf(transfer,"    dst->image.frame_count ="));
  const rotate=replace(wineFunction(path,"GdipImageRotateFlip"),"    bitmap = (GpBitmap*)image;",
    `    bitmap = (GpBitmap*)image;
    if (bitmap->lockmode || bitmap->metadata_reader || image->decoder || image->encoder)
    {
        stat = bitmap->lockmode ? ObjectBusy : NotImplemented;
        image_unlock(image);
        return stat;
    }`)
    .replaceAll("bitmap->stride *", "(INT_PTR)bitmap->stride *");
  // The in-memory decoder populates Wine's packed property cache directly.
  // Retain the cache and empty-image cases without pulling in WIC enumeration.
  function cachedProperties(fn) {
    const end=indexOf(fn,"\n\n",indexOf(fn,"    if (!reader)"));
    return fn.slice(0,end)+"\n    return NotImplemented;\n}";
  }
  writeFileSync(join(work, "wine-gdiplus-bitmap.inc"), [
    source.slice(0, indexOf(source, "#include")),
    section(source, "static inline void getpixel_1bppIndexed(", "GpStatus WINGDIPAPI GdipBitmapGetPixel("),
    section(source, "static unsigned int absdiff(", "GpStatus WINGDIPAPI GdipBitmapSetPixel("),
    wineFunction(join(wine, "dlls/gdiplus/gdiplus.c"), "convert_32bppARGB_to_32bppPARGB"),
    section(source, "GpStatus convert_pixels(", "/* This function returns a pointer to an array of pixels"),
    lock,
    unlock,
    wineFunction(path, "GdipBitmapSetResolution"),
    area,
    clone,
    wineFunction(path, "generate_halftone_palette"),
    wineFunction(path, "get_screen_resolution"),
    create,
    wineFunction(path,"GdipCreateBitmapFromGraphics"),
    section(source,"struct image_format_dimension\n{","GpStatus WINGDIPAPI GdipImageGetFrameCount("),
    ...methods("image","GdipImageGetFrameDimensionsCount GdipImageGetFrameDimensionsList"),
    wineFunction(path, "GdipDisposeImage"),
    replace(wineFunction(path,"GdipGetPropertyCount"),
      "IWICMetadataReader_GetCount(((GpBitmap *)image)->metadata_reader, num);","return NotImplemented;"),
    ...methods("image","GdipGetPropertyIdList GdipGetPropertyItemSize GdipGetPropertyItem "+
      "GdipGetPropertySize GdipGetAllPropertyItems").map(cachedProperties),
    wineFunction(path,"add_property"),
    ...methods("image","png_read_gamma png_read_whitepoint png_read_chromaticity").map(fn=>
      replace(fn,"IWICMetadataReader *reader","const png_fixed_point *values")
        .replaceAll(/get_ulong_by_index\(reader, (\d)\)/g,"values[$1]")),
    move,
    rotate,
  ].join("\n"));
}
