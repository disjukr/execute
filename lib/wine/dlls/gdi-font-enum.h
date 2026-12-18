/* Font callback records use the pinned Wine win32u/font.c
 * get_face_enum_data convention: TrueType design metrics scaled to 32 ppem.
 * Use the font's actual ANSI/Hangul character sets for both private and
 * installed faces. */
struct font_enum_row {
    ENUMLOGFONTEXW log;
    NEWTEXTMETRICEXW metric;
};

static UINT enum_name_length(const WCHAR *name)
{
    UINT n=0;
    while (name[n]) n++;
    return n;
}

static BOOL enum_name_equal(const WCHAR *left,const WCHAR *right)
{
    while (*left && *left==*right) { left++; right++; }
    if (*left<128 && *right<128 && (*left|32)!=(*right|32)) return FALSE;
    return *left==*right || !RtlCompareUnicodeStrings(left,enum_name_length(left),right,enum_name_length(right),TRUE);
}

static BOOL font_enum_record(const struct gdi_face_design *face,BYTE charset,struct font_enum_row *row)
{
    const LOGFONTW request={.lfHeight=-(INT)face->em};
    TEXTMETRICW design;
    UINT scale;
    if (!sfnt_text_metrics(face,&request,charset,&design,&scale) ||
        !sfnt_name(face->names,4,0,row->log.elfFullName,ARRAYSIZE(row->log.elfFullName)) ||
        !sfnt_name(face->names,2,17,row->log.elfStyle,ARRAYSIZE(row->log.elfStyle))) return FALSE;
    region_memcpy(&row->metric.ntmTm,&design,sizeof(design));
    NEWTEXTMETRICW *metric=&row->metric.ntmTm;
    metric->tmHeight=scale_face_int(design.tmHeight,32,face->em);
    if (metric->tmHeight<=0) return FALSE;
#define ENUM_SCALE(x) scale_face_int(design.x,metric->tmHeight,design.tmHeight)
    metric->tmAscent=ENUM_SCALE(tmAscent);
    metric->tmDescent=metric->tmHeight-metric->tmAscent;
    metric->tmInternalLeading=ENUM_SCALE(tmInternalLeading);
    metric->tmExternalLeading=ENUM_SCALE(tmExternalLeading);
    metric->tmAveCharWidth=ENUM_SCALE(tmAveCharWidth);
    metric->tmMaxCharWidth=ENUM_SCALE(tmMaxCharWidth);
#undef ENUM_SCALE
    metric->ntmSizeEM=face->em;
    metric->ntmCellHeight=design.tmHeight;
    metric->ntmAvgWidth=face->average_width;
    UINT style=sfnt_u16(face->os2.bytes+62);
    metric->ntmFlags=(face->italic ? NTM_ITALIC : 0)|(style&32 ? NTM_BOLD : 0);
    if (!metric->ntmFlags) metric->ntmFlags=NTM_REGULAR;
    for (UINT i=0;i<4;i++) row->metric.ntmFontSig.fsUsb[i]=sfnt_u32(face->os2.bytes+42+4*i);
    for (UINT i=0;i<2;i++) row->metric.ntmFontSig.fsCsb[i]=sfnt_u32(face->os2.bytes+78+4*i);
    row->log.elfLogFont=(LOGFONTW){
        .lfHeight=metric->tmHeight,.lfWidth=metric->tmAveCharWidth,
        .lfWeight=metric->tmWeight,.lfItalic=metric->tmItalic,.lfCharSet=charset,
        .lfOutPrecision=OUT_STROKE_PRECIS,.lfClipPrecision=CLIP_STROKE_PRECIS,
        .lfQuality=DRAFT_QUALITY,.lfPitchAndFamily=(metric->tmPitchAndFamily&0xf1)+1,
    };
    region_memcpy(row->log.elfLogFont.lfFaceName,face->family,sizeof(face->family));
    /* Neutral standalone guest, using the pinned Wine English labels. */
    static const WCHAR latin[]=L"Western",hangul[]=L"Hangul";
    if (charset==ANSI_CHARSET) region_memcpy(row->log.elfScript,latin,sizeof(latin));
    else region_memcpy(row->log.elfScript,hangul,sizeof(hangul));
    return TRUE;
}

static BOOL duplicate_font_row(const struct font_enum_row *rows,SIZE_T count,
                               const struct font_enum_row *candidate,BOOL named)
{
    const LOGFONTW *lf=&candidate->log.elfLogFont;
    for (SIZE_T i=0;i<count;i++) {
        const LOGFONTW *previous=&rows[i].log.elfLogFont;
        if (previous->lfCharSet!=lf->lfCharSet || !enum_name_equal(previous->lfFaceName,lf->lfFaceName))
            continue;
        if (!named || (previous->lfWeight==lf->lfWeight && previous->lfItalic==lf->lfItalic &&
                       enum_name_equal(rows[i].log.elfFullName,candidate->log.elfFullName) &&
                       enum_name_equal(rows[i].log.elfStyle,candidate->log.elfStyle))) return TRUE;
    }
    return FALSE;
}

#include "gdi-font-catalog.h"

struct font_rows {
    struct font_enum_row *data;
    SIZE_T count,capacity;
};

static BOOL append_font_row(struct font_rows *list,const struct font_enum_row *row,const WCHAR *name)
{
    if ((name && !enum_name_equal(name,row->log.elfLogFont.lfFaceName) &&
                 !enum_name_equal(name,row->log.elfFullName)) ||
        duplicate_font_row(list->data,list->count,row,name!=NULL)) return TRUE;
    if (list->count==list->capacity) {
        if (list->capacity>~(SIZE_T)0/(2*sizeof(*row))) return FALSE;
        list->capacity=list->capacity ? list->capacity*2 : 8;
        SIZE_T bytes=list->capacity*sizeof(*row);
        void *data=list->data ? HeapReAlloc(GetProcessHeap(),0,list->data,bytes) : malloc(bytes);
        if (!data) return FALSE;
        list->data=data;
    }
    region_memcpy(list->data+list->count++,row,sizeof(*row));
    return TRUE;
}

INT WINAPI EnumFontFamiliesExW(HDC hdc,LOGFONTW *filter,FONTENUMPROCW callback,LPARAM arg,DWORD flags)
{
    if (!callback || flags || (filter && face_name_length(filter->lfFaceName)==LF_FACESIZE)) {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return 0;
    }
    DC *dc=get_dc_obj(hdc);
    if (!dc) {RtlSetLastWin32Error(ERROR_INVALID_HANDLE);return 0;}
    BOOL enabled=!dc->attr->disabled;
    GDI_ReleaseObj(hdc);
    if (!enabled) return 0;

    BYTE requested=filter ? filter->lfCharSet : DEFAULT_CHARSET;
    const WCHAR *name=filter && filter->lfFaceName[0] ? filter->lfFaceName : NULL;
    struct font_rows rows={0};
    ensure_installed_faces();
    INT result=1;
    pthread_mutex_lock(&gdi_lock);
    for (const struct registered_font_resource *font=registered_fonts;font;font=font->next) {
        if (!font->path || (font->flags&FR_NOT_ENUM)) continue;
        for (UINT i=0;i<2;i++) {
            BYTE charset=i ? HANGEUL_CHARSET : ANSI_CHARSET;
            if (!(font->face.charsets&(1u<<i)) || (requested!=DEFAULT_CHARSET && requested!=charset)) continue;
            struct font_enum_row row;
            gdi_memset(&row,0,sizeof(row));
            if (font_enum_record(&font->face,charset,&row) && !append_font_row(&rows,&row,name)) {
                result=0;
                goto snapshot_done;
            }
        }
    }
snapshot_done:
    pthread_mutex_unlock(&gdi_lock);
    for (UINT j=0;result && j<installed_count;j++) {
        const struct installed_face *face=installed_faces+j;
        for (UINT i=0;i<2;i++) {
            BYTE charset=i ? HANGEUL_CHARSET : ANSI_CHARSET;
            if (!(face->charsets&(1u<<i)) || (requested!=DEFAULT_CHARSET && requested!=charset)) continue;
            if (!append_font_row(&rows,&face->rows[i],name)) { result=0; break; }
        }
    }
    /* User callback may remove or add fonts. No DC, cache or pointers to
     * mutable registration records are kept live across a callback. */
    for (SIZE_T i=0;result && i<rows.count;i++)
        result=callback(&rows.data[i].log.elfLogFont,(const TEXTMETRICW *)&rows.data[i].metric,
                        TRUETYPE_FONTTYPE,arg);
    if (rows.data) free(rows.data);
    return result;
}

INT WINAPI EnumFontsW(HDC hdc,const WCHAR *name,FONTENUMPROCW callback,LPARAM arg)
{
    if (!name) return EnumFontFamiliesExW(hdc,NULL,callback,arg,0);
    if (!*name) return 1; /* Legacy Wine behavior for explicit empty name. */
    LOGFONTW filter={.lfCharSet=DEFAULT_CHARSET};
    for (UINT i=0;i<LF_FACESIZE-1 && name[i];i++) filter.lfFaceName[i]=name[i];
    return EnumFontFamiliesExW(hdc,&filter,callback,arg,0);
}
