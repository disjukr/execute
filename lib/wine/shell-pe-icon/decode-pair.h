#ifndef EXECUTE_SHELL_PE_DECODE_PAIR_H
#define EXECUTE_SHELL_PE_DECODE_PAIR_H

#include <windows.h>

/* One admitted guest read produces both immutable top-down premultiplied
 * tiles and their resolved numeric resource identity. No output changes on
 * failure. This metadata is not a filesystem identity or generation token. */
struct execute_icon_frame_source { UINT image_id,language; };
struct execute_icon_pair {
    UINT group_id,group_language;
    struct execute_icon_frame_source small_source,large_source;
    BYTE small[16*16*4],large[32*32*4];
};
_Static_assert(sizeof(struct execute_icon_pair)==6*sizeof(UINT)+16*16*4+32*32*4,
               "private icon pair has no uninitialized padding");
/* Qualified exact-path read for the admitted guest filesystem, no extractor
 * construction/read before the pair. Same validation and all-or-none output. */
HRESULT execute_pe_icon_decode_pair_path(PCWSTR path,INT index,struct execute_icon_pair *out);

#endif
