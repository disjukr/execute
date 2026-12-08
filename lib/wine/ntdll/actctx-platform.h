/* Guest platform adapters for Wine's PE activation-context resources. */
#include "loader-platform.h"
#include <string.h>
#include "winbase.h"
#include "winternl.h"

/* The activation-context builder formats four USHORT version components. */
static int actctx_version(WCHAR *out, SIZE_T count, USHORT major, USHORT minor,
                          USHORT build, USHORT revision)
{
    unsigned fields[] = { major, minor, build, revision };
    WCHAR buffer[4 * 5 + 3];
    unsigned cursor = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(fields); ++i)
    {
        if (i) buffer[cursor++] = '.';
        unsigned first = cursor, value = fields[i];
        do
        {
            buffer[cursor++] = '0' + value % 10;
            value /= 10;
        } while (value);
        for (unsigned a = first, b = cursor - 1; a < b; ++a, --b)
        {
            WCHAR c = buffer[a];
            buffer[a] = buffer[b];
            buffer[b] = c;
        }
    }
    if (cursor >= count) return -1;
    memcpy(out, buffer, cursor * sizeof(WCHAR));
    out[cursor] = 0;
    return cursor;
}

/* No user or system UI language preferences have been initialized. */
static ULONG guest_resource_lcids(LANGID *out, LANGID lang)
{
    ULONG n = 0;
    if (PRIMARYLANGID(lang) != LANG_NEUTRAL)
    {
        out[n++] = lang;
        LANGID neutral = MAKELANGID(PRIMARYLANGID(lang), SUBLANG_NEUTRAL);
        if (neutral != lang) out[n++] = neutral;
    }
    out[n++] = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
    if (PRIMARYLANGID(lang) == LANG_NEUTRAL)
        out[n++] = MAKELANGID(LANG_ENGLISH, SUBLANG_DEFAULT);
    return n;
}
