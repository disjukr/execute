/* GDI callback records have the same layout on both ABIs. Capture the
 * native results before calling any PE32 code, so reentrant registrations
 * cannot invalidate a row and no emulated callback crosses the ABI. */
struct font_row32 {
    ENUMLOGFONTEXW log;
    NEWTEXTMETRICEXW metric;
    DWORD type;
};
_Static_assert(sizeof(struct font_row32)==452,"Unicode font enumeration record");

#ifdef _WIN64
struct font_list32 {
    struct font_row32 *rows;
    DWORD capacity,count;
};
static int CALLBACK collect_font32(const LOGFONTW *font,const TEXTMETRICW *metric,DWORD type,LPARAM param)
{
    struct font_list32 *list=(void *)param;
    if (list->count<list->capacity) {
        struct font_row32 *row=&list->rows[list->count];
        __builtin_memcpy(&row->log,font,sizeof(row->log));
        __builtin_memcpy(&row->metric,metric,sizeof(row->metric));
        row->type=type;
    }
    list->count++;
    return 1;
}
S(GuestFontList) {
    struct font_list32 list={P(2),a[3],0};
    if (!EnumFontFamiliesExW(H(0),P(1),collect_font32,(LPARAM)&list,a[4])) return MAXDWORD;
    return list.count;
}
#else
DWORD WINAPI GuestFontList(HDC,LOGFONTW *,struct font_row32 *,DWORD,DWORD);

INT WINAPI EnumFontFamiliesExW(HDC dc,LOGFONTW *filter,FONTENUMPROCW callback,LPARAM arg,DWORD flags)
{
    struct font_row32 *rows;
    DWORD capacity=filter && filter->lfFaceName[0] ? 16 : 256,count;
    INT result=1;
    if (!callback) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    for (;;) {
        if (capacity>MAXDWORD/sizeof(*rows) || !(rows=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(*rows)))) {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
        count=GuestFontList(dc,filter,rows,capacity,flags);
        if (count<=capacity) break;
        DWORD error=GetLastError();
        HeapFree(GetProcessHeap(),0,rows);
        if (count==MAXDWORD) { SetLastError(error); return 0; }
        capacity=count;
    }
    for (DWORD i=0;i<count && result;i++)
        result=callback(&rows[i].log.elfLogFont,(const TEXTMETRICW *)&rows[i].metric,rows[i].type,arg);
    HeapFree(GetProcessHeap(),0,rows);
    return result;
}

INT WINAPI EnumFontsW(HDC dc,const WCHAR *name,FONTENUMPROCW callback,LPARAM param)
{
    if (!name) return EnumFontFamiliesExW(dc,NULL,callback,param,0);
    if (!*name) return 1;
    LOGFONTW filter={.lfCharSet=DEFAULT_CHARSET};
    for (unsigned i=0;i<LF_FACESIZE-1 && name[i];i++) filter.lfFaceName[i]=name[i];
    return EnumFontFamiliesExW(dc,&filter,callback,param,0);
}
#endif
