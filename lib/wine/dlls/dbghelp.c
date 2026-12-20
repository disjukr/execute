/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>

NTSYSAPI PIMAGE_NT_HEADERS NTAPI RtlImageNtHeader(void *);
NTSYSAPI void *NTAPI RtlImageRvaToVa(const IMAGE_NT_HEADERS *,void *,ULONG,IMAGE_SECTION_HEADER **);

/* Wine dbghelp/dbghelp.c starts with undecoration enabled. This provider
 * has no symbol sessions or registered option callbacks yet. */
static DWORD dbghelp_options=0x00000002; /* SYMOPT_UNDNAME */
DWORD WINAPI SymSetOptions(DWORD options)
{
    return dbghelp_options=options;
}
#include "wine-functions.inc"
