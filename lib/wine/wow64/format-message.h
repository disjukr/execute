/* Wine reads the guest va_list in 32-bit mode, including positional
 * inserts, variable widths, and pairs of DWORDs for I64. Only the final
 * bounded printf operation uses the native ntdll formatter. */
#include "../../process/layout.h"
#include "../dlls/format-message.h"

DWORD WINAPI GuestStatusToError(NTSTATUS);
int WINAPI GuestFormatInsert(WCHAR *, SIZE_T, const WCHAR *, const DWORD *);

static int message_snwprintf(WCHAR *dest, size_t cap, size_t limit, const WCHAR *fmt,
                             DWORD a, DWORD b, DWORD c, DWORD d, DWORD e)
{
    DWORD args[] = {a,b,c,d,e};
    if (!cap || limit >= cap) return -1;
    int len = GuestFormatInsert(dest, cap, fmt, args);
    if (len < 0 || (size_t)len > limit) {
        dest[cap-1] = 0;
        return -1;
    }
    return len;
}

static BOOL set_ntstatus(NTSTATUS status)
{
    if (status) SetLastError(GuestStatusToError(status));
    return !status;
}

static WCHAR *guest_find_char(const WCHAR *s, WCHAR ch)
{
    do if (*s == ch) return (WCHAR *)s; while (*s++);
    return NULL;
}

static void message_move(void *dest, const void *src, size_t count)
{
    BYTE *out = dest;
    const BYTE *in = src;
    if (out > in) {
        while (count) { --count; out[count] = in[count]; }
    } else {
        for (size_t i=0; i<count; ++i) out[i] = in[i];
    }
}

#define registry_copy message_move
#define ARRAY_SIZE ARRAYSIZE
#include <lmerr.h>
#define DECLSPEC_HOTPATCH
#define GetModuleHandleW PortGetModuleHandleW
#define FormatMessageW PortFormatMessageW
#define FormatMessageA PortFormatMessageA
#include "wine-format-message.inc"
#undef FormatMessageA
#undef FormatMessageW
#undef GetModuleHandleW
#undef DECLSPEC_HOTPATCH
#undef ARRAY_SIZE
#undef registry_copy
