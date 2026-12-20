/* SPDX-License-Identifier: LGPL-2.1-or-later
 * GDI stores the original cmap and kern tables with the selected face.
 * Search the glyph pairs directly rather than building a reverse Unicode
 * map and enumerating every pair in the font for each string. */
static int *kern_string(HDC hdc,const WCHAR *text,int count,int *total)
{
    *total=0;
    int *values=calloc((SIZE_T)count,sizeof(*values));
    if (!values) return NULL;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) { free(values); return NULL; }
    browser_device *device=(browser_device *)dc->physDev;
    if (dc->physDev!=&dc->nulldrv && device->selected_face && count>1) {
        const struct registered_font_resource *font=device->selected_face;
        struct sfnt_view pairs=font_kern_pairs(font);
        if (pairs.size) {
            UINT previous=sfnt_glyph_index(&font->face,text[0]);
            for (int i=1;i<count;i++) {
                UINT glyph=sfnt_glyph_index(&font->face,text[i]);
                DWORD key=(previous<<16)|glyph;
                previous=glyph;
                UINT low=0,high=pairs.size/6;
                while (low<high) {
                    UINT mid=low+(high-low)/2;
                    const BYTE *pair=pairs.bytes+6*mid;
                    DWORD current=sfnt_u32(pair);
                    if (key<current) high=mid;
                    else if (key>current) low=mid+1;
                    else {
                        values[i-1]=scale_face_int(sfnt_i16(pair+4),device->selected_scale.x,65536);
                        *total=(int)((UINT)*total+values[i-1]);
                        break;
                    }
                }
            }
        }
    }
    release_dc_ptr(dc);
    return values;
}

#define FIXME(...)
#include "wine-character-placement.inc"
#undef FIXME
