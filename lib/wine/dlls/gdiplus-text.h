/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Keep Wine's font and string-format objects in the guest. The worker resolves
 * installed browser fonts for the layout and rasterization of the same run. */
#include "../../process/process-services.h"

unsigned GuiRequest(HWND, unsigned, unsigned, unsigned *);

static SRWLOCK font_cs=SRWLOCK_INIT;
static int compare_family(const WCHAR *a,const WCHAR *b)
{
    while (*a && *a==*b) { a++; b++; }
    if (*a<128 && *b<128 && (*a|32)!=(*b|32)) return 1;
    return *a!=*b && CompareStringOrdinal(a,-1,b,-1,TRUE)!=CSTR_EQUAL;
}

static void set_family_metrics(GpFontFamily *family,const NEWTEXTMETRICW *metrics)
{
    /* GDI reports cell height and em in design units. Its other distances
     * are scaled to the enumeration height in pixels. */
    UINT cell=metrics->ntmCellHeight,height=metrics->tmHeight;
    family->em_height=metrics->ntmSizeEM;
    family->ascent=(cell*metrics->tmAscent+height/2)/height;
    family->descent=cell-family->ascent;
    family->line_spacing=cell+(cell*metrics->tmExternalLeading+height/2)/height;
    family->dpi=96;
}

#include "wine-gdiplus-fonts.inc"

/* Both guest ABIs provide x87 FPATAN without a CRT dependency. */
static REAL gdiplus_atan2(REAL y, REAL x)
{
    REAL angle;
    __asm__ volatile("flds %1; flds %2; fpatan; fstps %0"
                     : "=m"(angle) : "m"(y), "m"(x) : "st", "st(1)");
    return angle;
}
#include "wine-gdiplus-logfont.inc"

static BOOL browser_family_metrics(GpFontFamily *family);

GpStatus WINGDIPAPI GdipCreateFontFamilyFromName(GDIPCONST WCHAR *name,
    GpFontCollection *collection,GpFontFamily **out)
{
    if (!name || !out) return InvalidParameter;
    *out=NULL;
    UINT n=0;
    while (n<LF_FACESIZE && name[n]) ++n;
    if (!n || n==LF_FACESIZE) return FontFamilyNotFound;
    GpFontCollection *fonts=collection;
    if (!fonts && GdipNewInstalledFontCollection(&fonts)!=Ok) fonts=&installedFontCollection;
    AcquireSRWLockShared(&font_cs);
    for (int i=0;i<fonts->count;i++) {
        GpFontFamily *item=fonts->FontFamilies[i];
        if (!compare_family(name,item->FamilyName) || !compare_family(name,item->VerticalFamilyName)) {
            GpStatus status=GdipCloneFontFamily(item,out);
            ReleaseSRWLockShared(&font_cs);
            return status;
        }
    }
    ReleaseSRWLockShared(&font_cs);
    if (collection) return FontFamilyNotFound;
    GpFontFamily *family=calloc(1,sizeof(*family));
    if (!family) return OutOfMemory;
    memcpy(family->FamilyName,name,(n+1)*sizeof(WCHAR));
    family->ref=1;
    family->dpi=96;
    if (!browser_family_metrics(family)) { free(family); return FontFamilyNotFound; }
    *out=family;
    return Ok;
}

GpStatus WINGDIPAPI GdipCreateFont(GDIPCONST GpFontFamily *family,REAL em,INT style,
                                   Unit unit,GpFont **out)
{
    if (!family || !out || !(em>0) || !(em<=65536) || (unsigned)unit>UnitMillimeter)
        return InvalidParameter;
    GpFont *font=calloc(1,sizeof(*font));
    if (!font) return OutOfMemory;
    font->unit=unit;
    font->emSize=em;
    GdipCloneFontFamily((GpFontFamily *)family,&font->family);
    TEXTMETRICW *tm=&font->otm.otmTextMetrics;
    tm->tmWeight=(style&FontStyleBold) ? FW_BOLD : FW_REGULAR;
    tm->tmItalic=!!(style&FontStyleItalic);
    tm->tmUnderlined=!!(style&FontStyleUnderline);
    tm->tmStruckOut=!!(style&FontStyleStrikeout);
    *out=font;
    return Ok;
}

GpStatus WINGDIPAPI GdipCreateFontFromLogfontW(HDC hdc,GDIPCONST LOGFONTW *lf,GpFont **out)
{
    if (!lf || !out) return InvalidParameter;
    GpFontFamily *family;
    GpStatus status=GdipCreateFontFamilyFromName(*lf->lfFaceName ? lf->lfFaceName : L"System",NULL,&family);
    if (status!=Ok) return status;
    INT style=(lf->lfWeight>FW_REGULAR ? FontStyleBold : 0) |
        (lf->lfItalic ? FontStyleItalic : 0) | (lf->lfUnderline ? FontStyleUnderline : 0) |
        (lf->lfStrikeOut ? FontStyleStrikeout : 0);
    REAL size=lf->lfHeight;
    status=GdipCreateFont(family,size ? (size<0 ? -size : size) : 12,style,UnitPixel,out);
    if (status==Ok) (*out)->otm.otmTextMetrics.tmCharSet=lf->lfCharSet;
    GdipDeleteFontFamily(family);
    return status;
}

struct graphics_text {
    UINT64 face,text,pixels;
    UINT count;
    REAL em;
    INT style,flags,align,line_align,hotkey,trim;
    ARGB color;
    UINT capacity;
    RectF layout,bounds;
    INT characters,lines,left,top;
    UINT width,height;
};
_Static_assert(offsetof(struct graphics_text,bounds)==80 && sizeof(struct graphics_text)==120,
               "graphics text worker ABI");

/* A browser face may have no installed TrueType file in the guest. Measure
 * the same font as the layout worker at a large em to retain fractional sizes. */
static BOOL browser_family_metrics(GpFontFamily *family)
{
    struct graphics_text request={.face=(UINT_PTR)family->FamilyName,.em=1024};
    if (!GuiRequest(NULL,GUI_GDIPLUS_TEXT,2,(unsigned *)&request)) return FALSE;
    REAL ascent=-request.bounds.Y, height=request.bounds.Height;
    if (!(height>=1 && height<=65535 && ascent>=0 && ascent<=height)) return FALSE;
    family->em_height=(UINT16)request.em;
    family->ascent=(UINT16)(ascent+0.5f);
    family->line_spacing=(UINT16)(height+0.5f);
    family->descent=family->line_spacing-family->ascent;
    return TRUE;
}

static GpStatus gp_text(GpGraphics *g,GDIPCONST WCHAR *text,INT length,GDIPCONST GpFont *font,
        GDIPCONST RectF *layout,GDIPCONST GpStringFormat *format,GDIPCONST GpBrush *brush,
        RectF *bounds,INT *characters,INT *lines)
{
    if (!g || !text || !font || !layout || length< -1) return InvalidParameter;
    if (g->busy) return ObjectBusy;
    if (brush && brush->bt!=BrushTypeSolidColor) return NotImplemented;
    if (length==-1) {
        length=0;
        while (length<16384 && text[length]) ++length;
        if (length==16384 && text[length]) return OutOfMemory;
    }
    if (length>16384) return OutOfMemory;
    if (!format) format=&default_drawstring_format;
    struct graphics_text request={
        .face=(UINT_PTR)font->family->FamilyName,.text=(UINT_PTR)text,.count=length,
        .em=units_to_pixels(font->emSize,font->unit,g->yres ? g->yres : font->family->dpi,g->printer_display),
        .flags=format->attr,.align=format->align,.line_align=format->line_align,
        .hotkey=format->hkprefix,.trim=format->trimming,.layout=*layout,
        .color=brush ? ((const GpSolidFill *)brush)->color : 0,
    };
    GdipGetFontStyle((GpFont *)font,&request.style);
    if (!GuiRequest(NULL,GUI_GDIPLUS_TEXT,0,(unsigned *)&request)) return GenericError;
    if (bounds) *bounds=request.bounds;
    if (characters) *characters=request.characters;
    if (lines) *lines=request.lines;
    if (!brush || !request.width || !request.height) return Ok;
    if ((UINT64)request.width*request.height>4194304) return OutOfMemory;
    request.capacity=request.width*request.height*4;
    BYTE *pixels=malloc(request.capacity);
    if (!pixels) return OutOfMemory;
    request.pixels=(UINT_PTR)pixels;
    GpStatus status=GenericError;
    if (GuiRequest(NULL,GUI_GDIPLUS_TEXT,1,(unsigned *)&request)) {
        HDC dc;
        status=gp_begin(g,&dc);
        if (status==Ok)
            status=gp_end(g,dc,ExecuteDrawArgb(dc,request.left,request.top,request.width,request.height,
                pixels,request.width*4,request.width,request.height,gp_alpha_target(g)));
    }
    free(pixels);
    return status;
}

GpStatus WINGDIPAPI GdipMeasureString(GpGraphics *g,GDIPCONST WCHAR *text,INT length,
        GDIPCONST GpFont *font,GDIPCONST RectF *layout,GDIPCONST GpStringFormat *format,
        RectF *bounds,INT *characters,INT *lines)
{
    if (!bounds) return InvalidParameter;
    return gp_text(g,text,length,font,layout,format,NULL,bounds,characters,lines);
}

GpStatus WINGDIPAPI GdipDrawString(GpGraphics *g,GDIPCONST WCHAR *text,INT length,
        GDIPCONST GpFont *font,GDIPCONST RectF *layout,GDIPCONST GpStringFormat *format,
        GDIPCONST GpBrush *brush)
{
    if (!brush) return InvalidParameter;
    return gp_text(g,text,length,font,layout,format,brush,NULL,NULL,NULL);
}
