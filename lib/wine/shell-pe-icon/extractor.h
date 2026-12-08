#ifndef EXECUTE_SHELL_PE_EXTRACTOR_H
#define EXECUTE_SHELL_PE_EXTRACTOR_H

#include <windows.h>
#include <shlobj.h>
#include <stddef.h>
#include "decode-pair.h"

/* The MinGW legacy C declaration lacks inherited IUnknown entries.
 * Preserve the actual Wine/Windows COM wire order for the AMD64 probe. */
struct execute_icon_vtable
{
    HRESULT (WINAPI *QueryInterface)(IExtractIconW *,REFIID,void **);
    ULONG (WINAPI *AddRef)(IExtractIconW *);
    ULONG (WINAPI *Release)(IExtractIconW *);
    HRESULT (WINAPI *GetIconLocation)(IExtractIconW *,UINT,PWSTR,UINT,INT *,UINT *);
    HRESULT (WINAPI *Extract)(IExtractIconW *,PCWSTR,UINT,HICON *,HICON *,UINT);
};
struct execute_icon_iface { const struct execute_icon_vtable *vtable; };
_Static_assert(offsetof(struct execute_icon_vtable,GetIconLocation)==3*sizeof(void *) &&
               offsetof(struct execute_icon_vtable,Extract)==4*sizeof(void *),"COM ABI");
static inline const struct execute_icon_vtable *icon_methods(IExtractIconW *icon)
{ return ((struct execute_icon_iface *)icon)->vtable; }

/* Deliberately private diagnostic; no COM registration or Shell default. */
HRESULT execute_pe_icon_extractor(PCWSTR path,INT index,IExtractIconW **out);
/* Independent real byte proof for the same COM extractor. No HICON is
 * manufactured; caller supplies exact-sized top-down premultiplied BGRA. */
HRESULT execute_pe_icon_decode(IExtractIconW *,PCWSTR path,INT index,UINT edge,
                               BYTE *pixels,SIZE_T bytes);

HRESULT execute_pe_icon_decode_pair(IExtractIconW *,PCWSTR path,INT index,
                                    struct execute_icon_pair *out);


#endif
