/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef EXECUTE_FONT_H
#define EXECUTE_FONT_H
#define EXECUTE_FONT_DESIGN 0xffff0104u
struct font_design_request {
    uintptr_t bytes, face, snapshot;
    unsigned size;
};
#include "../wine/dlls/dwrite-font-snapshot.h"

/* Parse immutable names once per registration, including the negative
 * result for a face without an enumerable style. */
static void sfnt_snapshot(const struct gdi_face_design *face,struct dwrite_font_snapshot *row)
{
    if (!sfnt_name_with_language(face->names,1,16,row->family,128,&row->family_language) ||
        !sfnt_name_with_language(face->names,2,17,row->style,64,&row->style_language)) return;
    row->glyph_count=face->glyph_count;
    row->weight=face->weight;
    row->stretch=sfnt_u16(face->os2.bytes+6);
    row->italic=face->italic;
}

#ifdef __wasm__
/* The caller owns the font bytes for the lifetime of the registration.
 * Convert all retained table views back to guest addresses before returning. */
static unsigned font_design(uintptr_t request)
{
    struct font_design_request q;
    if (!guest_can_access(request,sizeof(q),READ)) return 0;
    guest_read(&q,request,sizeof(q));
    if (!q.size || q.size>64*1024*1024 ||
        !guest_can_access(q.face,sizeof(struct gdi_face_design),WRITE) ||
        !guest_can_access(q.snapshot,sizeof(struct dwrite_font_snapshot),WRITE)) return 0;
    const BYTE *data=guest_linear(q.bytes,q.size,READ);
    if (!data) return 0;
    struct gdi_face_design face;
    struct dwrite_font_snapshot snapshot;
    __builtin_memset(&face,0,sizeof(face));
    __builtin_memset(&snapshot,0,sizeof(snapshot));
    if (!sfnt_read_face((struct sfnt_view){data,q.size},&face)) return 1;
    sfnt_snapshot(&face,&snapshot);
    struct sfnt_view *views[]={&face.char_map,&face.advances,&face.locations,
                               &face.outlines,&face.names,&face.os2};
    for (unsigned i=0;i<sizeof(views)/sizeof(*views);i++) {
        struct sfnt_view *v=views[i];
        if (v->bytes) v->bytes=(const BYTE *)(q.bytes+(uintptr_t)(v->bytes-data));
    }
    guest_write(q.face,&face,sizeof(face));
    guest_write(q.snapshot,&snapshot,sizeof(snapshot));
    return 2;
}
#endif
#endif
