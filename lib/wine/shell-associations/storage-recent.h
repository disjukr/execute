/* Windows.Storage diagnostic #903: only the two observed COMDLG tuples,
 * an owned physical guest PIDL, and the matching existing text path.
 * Delivery is private to the explicitly configured initial guest process.
 * No native Explorer messaging, registration, hyperlinks or host MRU. */
void WINAPI StorageRecordRecent(PCIDLIST_ABSOLUTE pidl,PCWSTR raw,PCWSTR third,PCWSTR fourth,
                                DWORD fifth,DWORD mode,DWORD seventh,BOOL eighth)
{
    if (!pidl || !raw || third || fourth || seventh || eighth!=TRUE ||
        !((fifth==1 && mode==2) || (fifth==0 && mode==3))) return;
    WCHAR decoded[MAX_PATH],canonical[MAX_PATH],actual[MAX_PATH];
    BOOL folder;
    if (!shell_pidl_path(pidl,decoded,&folder) || folder ||
        !shell_exec_path(decoded,actual,FALSE) || !shell_exec_path(raw,canonical,FALSE)) return;
    UINT length=shell_path_length(canonical);
    if (length<=7 || length!=shell_path_length(actual) ||
        RtlCompareUnicodeStrings(canonical,length,actual,length,TRUE)) return;
    static const WCHAR suffix[]=L".txt";
    if (RtlCompareUnicodeStrings(canonical+length-4,4,suffix,4,TRUE)) return;
    struct {
        LPCWSTR path;
        DWORD mode;
    } request={canonical,mode};
    GuiRequest(NULL,GUI_SHELL_RECENT,2,(unsigned *)&request);
}
