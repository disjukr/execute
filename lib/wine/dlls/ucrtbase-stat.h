/* Wine msvcrt/file.c stat adapters for the guest descriptor table.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <sys/stat.h>

int CDECL _getdrive(void)
{
    DWORD capacity=GetCurrentDirectoryW(0,NULL);
    while (capacity) {
        WCHAR *path=malloc((SIZE_T)capacity*sizeof(WCHAR));
        if (!path) return 0;
        DWORD length=GetCurrentDirectoryW(capacity,path);
        int drive=0;
        if (length>=2 && length<capacity && path[1]==':') {
            WCHAR c=towupper(path[0]);
            if (c>='A' && c<='Z') drive=c-'A'+1;
        }
        free(path);
        if (length<capacity) return drive;
        capacity=length;
    }
    return 0;
}

static __time64_t crt_stat_time(FILETIME ft)
{
    ULONGLONG ticks=((ULONGLONG)ft.dwHighDateTime<<32)|ft.dwLowDateTime;
    return ticks ? (__time64_t)(ticks/TICKSPERSEC)-(__time64_t)SECS_1601_TO_1970 : 0;
}

int CDECL _fstat64(int fd,struct _stat64 *buf)
{
    if (!MSVCRT_CHECK_PMT(buf!=NULL)) return -1;
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return -1;
    HANDLE handle=crt_file_handle(file);
    DWORD type=GetFileType(handle);
    memset(buf,0,sizeof(*buf));
    if (type==FILE_TYPE_PIPE || type==FILE_TYPE_CHAR) {
        buf->st_dev=buf->st_rdev=fd;
        buf->st_mode=type==FILE_TYPE_PIPE ? _S_IFIFO : _S_IFCHR;
        buf->st_nlink=1;
    } else {
        BY_HANDLE_FILE_INFORMATION info;
        if (!GetFileInformationByHandle(handle,&info)) {
            DWORD error=GetLastError();
            crt_unlock_descriptor(file);
            msvcrt_set_errno(error);
            return -1;
        }
        buf->st_mode=(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY ? _S_IFDIR|0111 : _S_IFREG)|0444;
        if (!(info.dwFileAttributes&FILE_ATTRIBUTE_READONLY)) buf->st_mode|=0222;
        buf->st_size=((ULONGLONG)info.nFileSizeHigh<<32)|info.nFileSizeLow;
        buf->st_atime=crt_stat_time(info.ftLastAccessTime);
        buf->st_mtime=crt_stat_time(info.ftLastWriteTime);
        buf->st_ctime=crt_stat_time(info.ftCreationTime);
        buf->st_nlink=info.nNumberOfLinks;
    }
    crt_unlock_descriptor(file);
    return 0;
}

#include "wine-ucrt-stat.inc"
#undef TOUL
#undef ALL_S_IREAD
#undef ALL_S_IWRITE
#undef ALL_S_IEXEC
