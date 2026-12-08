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

/* Wine's relationship APIs compare item identity, then return the remainder
 * of the original child list. Use the same validated Unicode identities as
 * ILIsEqual, including the two encodings of a drive-rooted list. An absent
 * My Computer wrapper is only an alternate encoding, not a different root. */
static const BYTE *shell_pidl_child(const BYTE *parent,const BYTE *child,BOOL immediate)
{
    WCHAR a[MAX_PATH],b[MAX_PATH];
    enum pidl_identity pk=shell_pidl_identity(parent,a),ck=shell_pidl_identity(child,b);
    if (pk==PIDL_UNSUPPORTED || ck==PIDL_UNSUPPORTED) return NULL;

    if (pk==PIDL_DESKTOP) {
        if (ck==PIDL_RELATIVE_PATH) return NULL;
        return !immediate || ck==PIDL_COMPUTER ? child : NULL;
    }
    if (pk==PIDL_COMPUTER) {
        if (ck==PIDL_COMPUTER) return immediate ? NULL : child+pidl_word(child);
        if (ck!=PIDL_DRIVE_PATH) return NULL;
        if (shell_pidl_my_computer(child)) child+=pidl_word(child);
    } else {
        if (pk!=ck) return NULL;
        UINT prefix=shell_path_length(a),total=shell_path_length(b);
        if (prefix>total || RtlCompareUnicodeStrings(a,prefix,b,prefix,TRUE)) return NULL;
        if (prefix<total) {
            const BYTE *last=scan_pidl(parent,NULL); /* Already validated above. */
            if ((a[prefix-1]!=L'\\' && b[prefix]!=L'\\') ||
                (pidl_word(last)>2 && last[2]==0x32)) return NULL;
        }

        if (pk==PIDL_DRIVE_PATH && shell_pidl_my_computer(child)) child+=pidl_word(child);
        UINT components=pk==PIDL_DRIVE_PATH; /* Include the drive SHITEMID. */
        for (UINT i=3;i<prefix;++i)
            if (i==3 || a[i-1]==L'\\') ++components;
        while (components--) child+=pidl_word(child);
    }

    WORD next=pidl_word(child);
    if (immediate && (!next || pidl_word(child+next))) return NULL;
    return child;
}

BOOL WINAPI ILIsParent(PCIDLIST_ABSOLUTE parent,PCIDLIST_ABSOLUTE child,BOOL immediate)
{
    return shell_pidl_child((const BYTE *)parent,(const BYTE *)child,immediate)!=NULL;
}

PUIDLIST_RELATIVE WINAPI ILFindChild(PIDLIST_ABSOLUTE parent,PCIDLIST_ABSOLUTE child)
{
    /* Wine accepts a null desktop prefix here, unlike ILIsParent. */
    static const WORD desktop=0;
    return (PUIDLIST_RELATIVE)shell_pidl_child(
        parent ? (const BYTE *)parent : (const BYTE *)&desktop,(const BYTE *)child,FALSE);
}
