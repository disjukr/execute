/* Pinned Wine shell32/shellord.c reads Explorer's per-user CabinetState
 * record or supplies local defaults when it can't load a usable record.
 * Use the same existing guest registry capability without an eager import
 * of (possibly native) Advapi32 or a new GUI service. */
LSTATUS WINAPI ShellGuestRegistryOpen(HKEY,LPCWSTR,DWORD,REGSAM,PHKEY);
LSTATUS WINAPI ShellGuestRegistryQuery(HKEY,LPCWSTR,LPDWORD,LPDWORD,LPBYTE,LPDWORD);
LSTATUS WINAPI ShellGuestRegistryClose(HKEY);

_Static_assert(sizeof(CABINETSTATE)==12 && offsetof(CABINETSTATE,fMenuEnumFilter)==8,
               "CABINETSTATE Windows ABI");

BOOL WINAPI ReadCabinetState(CABINETSTATE *out, int length)
{
    if (!out || length<(int)sizeof(*out)) return FALSE;

    CABINETSTATE small;
    CABINETSTATE *state=&small;
    // cLength is a WORD; a registry record above this cannot be valid.
    DWORD capacity=(unsigned)length>USHRT_MAX ? USHRT_MAX : (DWORD)length;
    HKEY key;
    LSTATUS status=ShellGuestRegistryOpen(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\CabinetState",
        0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_SUCCESS) {
        if (capacity>sizeof(small)) state=HeapAlloc(GetProcessHeap(),0,capacity);
        if (!state) {
            ShellGuestRegistryClose(key);
            return FALSE;
        }

        DWORD type=REG_NONE, size=capacity;
        status=ShellGuestRegistryQuery(key,L"Settings",NULL,&type,(BYTE *)state,&size);
        ShellGuestRegistryClose(key);
        /* Never publish a partial, differently typed or unsupported record. */
        if (status==ERROR_SUCCESS && type==REG_BINARY &&
            size>=sizeof(*state) && size<=capacity && state->cLength==size &&
            state->nVersion==CABINETSTATE_VERSION) {
            for (DWORD i=0;i<size;++i) ((BYTE *)out)[i]=((const BYTE *)state)[i];
            if (state!=&small) HeapFree(GetProcessHeap(),0,state);
            return TRUE;
        }
        if (state!=&small) HeapFree(GetProcessHeap(),0,state);
    }

    // Wine defaults are an in-memory result only; never repair/write the registry.
    for (size_t i=0;i<sizeof(*out);++i) ((BYTE *)out)[i]=0;
    out->cLength=sizeof(*out);
    out->nVersion=CABINETSTATE_VERSION;
    out->fSaveLocalView=-1;
    out->fSimpleDefault=-1;
    out->fAdminsCreateCommonGroups=-1;
    out->fMenuEnumFilter=SHCONTF_FOLDERS|SHCONTF_NONFOLDERS;
    return FALSE; /* Windows documents FALSE for a filled default result. */
}
