#include <stddef.h>
#define __fastfail execute_switchback_header_fastfail
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "ddk/wdm.h"
#include "../../process/layout.h"

/* AMD64 SwitchBack tables used by Windows 11 system DLLs. */
struct switchback_branch {
    const char *name;
    FARPROC procedure;
    ULONG flags;
    const char *description;
    ULONG compatibility_count;
    ULONG reserved[3];
    GUID compatibility[4];
    GUID id;
};

struct switchback_scenario {
    const char *name,*description,*reason;
    ULONG reserved[7];
    GUID id;
    ULONG branch_count;
    struct switchback_branch branches[];
};

struct switchback_scenarios {
    ULONG count;
    const struct switchback_scenario *entries[];
};

struct switchback_table {
    ULONG tag,version;
    void *cache,*reserved;
    const struct switchback_scenarios *scenarios;
};

C_ASSERT(sizeof(struct switchback_branch)==0x80);
C_ASSERT(offsetof(struct switchback_scenario,branches)==0x48);
C_ASSERT(offsetof(struct switchback_table,scenarios)==0x18);

/* The guest has no shim database and uses the Windows 10 compatibility
 * level of its default version profile. Return the matching branch or the
 * scenario's default without modifying the caller's cache. */
FARPROC WINAPI SbSelectProcedure(ULONG signature,ULONG mode,const struct switchback_table *table,ULONG index)
{
    static const GUID windows_10={0x8e0f7a12,0xbfb3,0x4fe8,{0xb9,0xa5,0x48,0xfd,0x50,0xa1,0x5a,0x9a}};
    if (!table || table->version!=0x01000000 || !table->scenarios || index>=table->scenarios->count)
        return NULL;
    const struct switchback_scenario *scenario=table->scenarios->entries[index];
    if (!scenario) return NULL;
    FARPROC fallback=NULL;
    for (ULONG i=0;i<scenario->branch_count;++i) {
        const struct switchback_branch *branch=&scenario->branches[i];
        if (!branch->procedure) continue;
        if (!branch->compatibility_count && !fallback) fallback=branch->procedure;
        for (ULONG j=0;j<min(branch->compatibility_count,ARRAY_SIZE(branch->compatibility));++j)
            if (IsEqualGUID(&branch->compatibility[j],&windows_10)) return branch->procedure;
    }
    return fallback;
}

BOOLEAN WINAPI RtlIsMultiUsersInSessionSku(void)
{
    const volatile KUSER_SHARED_DATA *data=(const void *)EXECUTE_SHARED_USER_DATA;
    return data->DbgMultiUsersInSessionSku;
}
