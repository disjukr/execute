/* The installed Windows 11 COMDLG32 reads only SSF_SHOWEXTENSIONS. Native
 * Windows.Storage inverts Explorer\Advanced\HideFileExt and merges just
 * that bit. Wine's older SHGetSettings path creates a registry key and
 * uses the opposite polarity; neither applies to this guest get operation.
 * No ShellState inheritance, other masks, or set mode in this subset. */
_Static_assert(sizeof(SHELLSTATE)==32 && offsetof(SHELLSTATE,lParamSort)==12 &&
               offsetof(SHELLSTATE,version)==20,"SHELLSTATE Windows ABI");

void WINAPI SHGetSetSettings(LPSHELLSTATE state,DWORD mask,BOOL set)
{
    if (!state || set || !(mask&SSF_SHOWEXTENSIONS)) return;

    DWORD saved=GetLastError();
    HKEY key;
    LSTATUS status=ShellGuestRegistryOpen(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
        0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_SUCCESS) {
        DWORD hidden,type=REG_NONE,size=sizeof(hidden);
        status=ShellGuestRegistryQuery(key,L"HideFileExt",NULL,&type,(BYTE *)&hidden,&size);
        ShellGuestRegistryClose(key);
        if (status==ERROR_SUCCESS && type==REG_DWORD && size==sizeof(hidden))
            state->fShowExtensions=hidden ? 0 : -1;
    }
    SetLastError(saved);
}
