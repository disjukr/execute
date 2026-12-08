/* Wine shell32/pidl.c compares validated namespace elements by parsing
 * names. For the guest filesystem subset use their Unicode long names;
 * dates, sizes and short ANSI aliases are not filesystem identity. */
enum pidl_identity {
    PIDL_UNSUPPORTED, PIDL_DESKTOP, PIDL_COMPUTER, PIDL_DRIVE_PATH, PIDL_RELATIVE_PATH
};

static enum pidl_identity shell_pidl_identity(const BYTE *item,WCHAR key[MAX_PATH])
{
    if (!item) return PIDL_UNSUPPORTED;
    if (!pidl_word(item)) return PIDL_DESKTOP;
    if (shell_pidl_my_computer(item) && !pidl_word(item+20)) return PIDL_COMPUTER;
    WCHAR path[MAX_PATH];
    if (shell_pidl_path((PCIDLIST_ABSOLUTE)item,path,NULL))
        return shell_exec_path(path,key,FALSE) ? PIDL_DRIVE_PATH : PIDL_UNSUPPORTED;

    /* Same-folder relative filesystem child IDs are comparable, but cannot
     * equal an absolute list without their common parent. The drive prefix
     * below is only for the existing component validator, not a resolution. */
    path[0]=L'C';path[1]=L':';path[2]=L'\\';
    UINT length=3, remaining=65536;
    while (remaining>=sizeof(WORD)) {
        WORD count=pidl_word(item);
        if (!count) {
            path[length]=0;
            return shell_exec_path(path,key,FALSE) ? PIDL_RELATIVE_PATH : PIDL_UNSUPPORTED;
        }
        if (count>remaining-sizeof(WORD) || !shell_pidl_component(item,path,&length))
            return PIDL_UNSUPPORTED;
        BOOL folder=item[2]!=0x32;
        item+=count;
        remaining-=count;
        if (pidl_word(item)) {
            if (!folder || length>=MAX_PATH-1) return PIDL_UNSUPPORTED;
            path[length++]=L'\\';
        }
    }
    return PIDL_UNSUPPORTED;
}

BOOL WINAPI ILIsEqual(PCIDLIST_ABSOLUTE first,PCIDLIST_ABSOLUTE second)
{
    WCHAR a[MAX_PATH], b[MAX_PATH];
    enum pidl_identity kind=shell_pidl_identity((const BYTE *)first,a);
    if (kind==PIDL_UNSUPPORTED || kind!=shell_pidl_identity((const BYTE *)second,b))
        return FALSE;
    if (kind==PIDL_DESKTOP || kind==PIDL_COMPUTER) return TRUE;
    return !RtlCompareUnicodeStrings(a,shell_path_length(a),b,shell_path_length(b),TRUE);
}
