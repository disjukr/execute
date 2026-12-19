static void check_volume_search(void)
{
    WCHAR name[51],back[50],roots[5];
    char ansi[51];
    DWORD mask=GetLogicalDrives(),seen=0,needed;
    if (!mask) ExitProcess(710);
    name[0]='!'; name[50]='?'; ansi[50]='?';
    if (FindFirstVolumeW(name,49)!=INVALID_HANDLE_VALUE ||
        GetLastError()!=ERROR_FILENAME_EXCED_RANGE || name[0]!='!') ExitProcess(711);
    HANDLE wide=FindFirstVolumeW(name,50),narrow=FindFirstVolumeA(ansi,50);
    if (wide==INVALID_HANDLE_VALUE || narrow==INVALID_HANDLE_VALUE || wide==narrow ||
        FindClose(wide) || GetLastError()!=ERROR_INVALID_HANDLE) ExitProcess(712);
    for (;;) {
        if (name[48]!='\\' || name[49] || name[50]!='?' || ansi[50]!='?' ||
            GetVolumePathNamesForVolumeNameW(name,NULL,0,&needed) ||
            GetLastError()!=ERROR_MORE_DATA || needed!=5 ||
            !GetVolumePathNamesForVolumeNameW(name,roots,5,&needed) ||
            roots[0]<'A' || roots[0]>'Z' || roots[1]!=':' || roots[2]!='\\' || roots[3] || roots[4] ||
            !GetVolumeNameForVolumeMountPointW(roots,back,50)) ExitProcess(713);
        for (unsigned i=0;i<50;i++)
            if (name[i]!=back[i] || name[i]!=(unsigned char)ansi[i]) ExitProcess(714);
        DWORD bit=1u<<(roots[0]-'A');
        if (!(mask&bit) || (seen&bit)) ExitProcess(715);
        seen|=bit;
        BOOL next=FindNextVolumeW(wide,name,50);
        if (!next && GetLastError()!=ERROR_NO_MORE_FILES) ExitProcess(716);
        if (FindNextVolumeA(narrow,ansi,50)!=next ||
            (!next && GetLastError()!=ERROR_NO_MORE_FILES)) ExitProcess(717);
        if (!next) break;
    }
    /* Both fixtures use only local drives. */
    if (seen!=mask || !FindVolumeClose(wide) || FindNextVolumeW(wide,name,50) ||
        GetLastError()!=ERROR_INVALID_HANDLE || FindVolumeClose(wide) ||
        GetLastError()!=ERROR_INVALID_HANDLE || !FindVolumeClose(narrow)) ExitProcess(718);
}
