/* Noninteractive FO_DELETE, following Wine shell32/shlfileop.c's
 * delete_files and SHELL_DeleteDirectoryW. All operations stay on Win32
 * guest paths. Do not descend into a directory reparse point.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static int shell_delete_item(WCHAR *path,UINT len,DWORD attrs)
{
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY))
        return DeleteFileW(path) ? ERROR_SUCCESS : GetLastError();
    if (!(attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        if (len+3>MAX_PATH) return ERROR_FILENAME_EXCED_RANGE;
        path[len]='\\';
        path[len+1]='*';
        path[len+2]=0;
        WIN32_FIND_DATAW next;
        HANDLE scan=FindFirstFileW(path,&next);
        if (scan!=INVALID_HANDLE_VALUE) {
            DWORD error=ERROR_SUCCESS;
            do {
                const WCHAR *leaf=next.cFileName;
                if (leaf[0]=='.' && (!leaf[1] || (leaf[1]=='.' && !leaf[2]))) continue;
                UINT end=len+1+shell_strlen(leaf);
                if (end>=MAX_PATH) { error=ERROR_FILENAME_EXCED_RANGE; break; }
                shell_strcpy(path+len+1,leaf);
                error=shell_delete_item(path,end,next.dwFileAttributes);
                if (error) break;
            } while (FindNextFileW(scan,&next));
            FindClose(scan);
            if (error) return error;
        }
        path[len]=0;
    }
    return RemoveDirectoryW(path) ? ERROR_SUCCESS : GetLastError();
}

int WINAPI SHFileOperationW(SHFILEOPSTRUCTW *op)
{
    if (!op || !op->pFrom) return ERROR_INVALID_PARAMETER;
    op->fAnyOperationsAborted=FALSE;
    if (op->wFunc!=FO_DELETE) return ERROR_CALL_NOT_IMPLEMENTED;
    if (!(op->fFlags&FOF_NOCONFIRMATION) || (op->fFlags&(FOF_WANTNUKEWARNING|FOF_ALLOWUNDO))) {
        op->fAnyOperationsAborted=TRUE;
        return ERROR_CANCELLED;
    }
    int ret=0;
    for (const WCHAR *from=op->pFrom;*from;from+=shell_strlen(from)+1) {
        WCHAR path[MAX_PATH];
        DWORD len=GetFullPathNameW(from,MAX_PATH,path,NULL);
        if (!len) return GetLastError();
        if (len>=MAX_PATH) return ERROR_FILENAME_EXCED_RANGE;
        while (len>3 && path[len-1]=='\\') path[--len]=0;
        if (len<=3) return ERROR_ACCESS_DENIED;
        for (UINT i=0;i<len;i++) if (path[i]=='*' || path[i]=='?') return ERROR_INVALID_NAME;
        DWORD attrs=GetFileAttributesW(path);
        if (attrs==INVALID_FILE_ATTRIBUTES) {ret=GetLastError();break;}
        ret=shell_delete_item(path,len,attrs);
        if (ret) break;
    }
    SetLastError(ERROR_SUCCESS);
    return ret;
}
