/* Filesystem lexical part of Windows.Storage!#850, reached from Shell32 ordinal
 * 850 by the matched AMD64 native COMDLG32 import. This is a comparison of
 * path strings, never a containment, existence or authorization check. */
/* Pinned Wine CompareStringOrdinal maps RtlCompareUnicodeStrings' result
 * to CSTR_*. Our prevalidated nonnegative lengths and nonnull pointers
 * only need equality, so reuse the existing guest NTDLL import route. */
__declspec(dllimport) LONG WINAPI RtlCompareUnicodeStrings(PCWSTR,SIZE_T,PCWSTR,SIZE_T,BOOLEAN);

enum shell_path_relation
{
    SHELL_PATH_UNRELATED=1,
    SHELL_PATH_SAME=2,
    SHELL_PATH_DESCENDANT=8,
    SHELL_PATH_DIRECT_CHILD=12
};

static BOOL shell_relation_length(PCWSTR path,int *length)
{
    int count=0;
    while (path[count]) {
        if (count==INT_MAX) return FALSE;
        ++count;
    }
    if (count && path[count-1]==L'\\') --count;
    *length=count;
    return TRUE;
}

DWORD WINAPI ShellPathRelation850(UINT_PTR base_or_csidl,PCWSTR candidate)
{
    WCHAR folder[MAX_PATH];
    PCWSTR base=(PCWSTR)base_or_csidl;
    if (!candidate) return SHELL_PATH_UNRELATED;
    if (base_or_csidl<0x10000) {
        /* Native BTR ECX,14 clears CREATE. Pass no extra bits, in
         * particular do not silently inject DONT_VERIFY. */
        int selector=(int)base_or_csidl & ~CSIDL_FLAG_CREATE;
        if (SHGetFolderPathW(NULL,selector,NULL,SHGFP_TYPE_CURRENT,folder)!=S_OK)
            return SHELL_PATH_UNRELATED;
        base=folder;
    }

    int base_end,candidate_end;
    if (!shell_relation_length(base,&base_end) ||
        !shell_relation_length(candidate,&candidate_end) ||
        base_end>candidate_end ||
        (base_end<candidate_end && candidate[base_end]!=L'\\') ||
        RtlCompareUnicodeStrings(candidate,base_end,base,base_end,TRUE)!=0)
        return SHELL_PATH_UNRELATED;
    if (base_end==candidate_end) return SHELL_PATH_SAME;
    for (int i=base_end+1;i<candidate_end;++i)
        if (candidate[i]==L'\\') return SHELL_PATH_DESCENDANT;
    return SHELL_PATH_DIRECT_CHILD;
}
