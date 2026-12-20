/* Drive and user queries adapted from Wine's dlls/mpr/wnet.c.
 * The network map, drive type and user identity all belong to the guest.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winnetwk.h>
#include <lmcons.h>
#include <limits.h>

static DWORD status_code(DWORD code)
{
    if (code) SetLastError(code);
    return code;
}

static DWORD get_connection(LPCWSTR local,void *out,DWORD *capacity,BOOL wide)
{
    if (!local || !capacity || (!out && *capacity)) return WN_BAD_POINTER;
    if (!local[0] || local[1]!=L':' || local[2]) return WN_BAD_LOCALNAME;
    WCHAR letter=local[0];
    if (letter>=L'a' && letter<=L'z') letter-=L'a'-L'A';
    if (letter<L'A' || letter>L'Z') return WN_BAD_LOCALNAME;

    UINT type=GetDriveTypeW(local);
    if (type==DRIVE_FIXED || type==DRIVE_CDROM || type==DRIVE_REMOVABLE || type==DRIVE_RAMDISK)
        return WN_NOT_CONNECTED;

    WCHAR key[]=L"Network\\X";
    key[ARRAYSIZE(key)-2]=letter;
    DWORD size=0;
    if (RegGetValueW(HKEY_CURRENT_USER,key,L"RemotePath",RRF_RT_REG_SZ,NULL,NULL,&size) ||
        size<sizeof(WCHAR)) return type==DRIVE_REMOTE ? WN_NOT_CONNECTED : WN_BAD_LOCALNAME;

    WCHAR *remote=HeapAlloc(GetProcessHeap(),0,size);
    if (!remote) return WN_OUT_OF_MEMORY;
    DWORD result=RegGetValueW(HKEY_CURRENT_USER,key,L"RemotePath",RRF_RT_REG_SZ,NULL,remote,&size);
    if (!result) {
        int count=wide ? lstrlenW(remote)+1 : WideCharToMultiByte(CP_ACP,0,remote,-1,NULL,0,NULL,NULL);
        if (!count) result=GetLastError();
        else if ((DWORD)count>*capacity) {
            *capacity=count;
            result=WN_MORE_DATA;
        } else {
            if (wide) lstrcpynW(out,remote,count);
            else if (!WideCharToMultiByte(CP_ACP,0,remote,-1,out,count,NULL,NULL)) result=GetLastError();
            if (!result && type!=DRIVE_REMOTE) result=WN_CONNECTION_CLOSED;
        }
    }
    HeapFree(GetProcessHeap(),0,remote);
    return result;
}

DWORD WINAPI WNetGetConnectionW(LPCWSTR local,LPWSTR out,DWORD *capacity)
{
    return status_code(get_connection(local,out,capacity,TRUE));
}

DWORD WINAPI WNetGetConnectionA(LPCSTR local,LPSTR out,DWORD *capacity)
{
    WCHAR name[3];
    if (!local || !capacity || (!out && *capacity)) return status_code(WN_BAD_POINTER);
    if (!MultiByteToWideChar(CP_ACP,0,local,-1,name,ARRAYSIZE(name))) return status_code(WN_BAD_LOCALNAME);
    return status_code(get_connection(name,out,capacity,FALSE));
}

DWORD WINAPI WNetGetUserW(LPCWSTR name,LPWSTR out,DWORD *capacity)
{
    if (!capacity || (!out && *capacity)) return status_code(WN_BAD_POINTER);
    if (GetUserNameW(out,capacity)) return WN_SUCCESS;
    DWORD error=GetLastError();
    return status_code(error==ERROR_INSUFFICIENT_BUFFER ? WN_MORE_DATA : error);
}

DWORD WINAPI WNetGetUserA(LPCSTR name,LPSTR out,DWORD *capacity)
{
    WCHAR user[UNLEN+1];
    DWORD size=ARRAYSIZE(user);
    if (!capacity || (!out && *capacity)) return status_code(WN_BAD_POINTER);
    if (!GetUserNameW(user,&size)) return GetLastError();
    int bytes=WideCharToMultiByte(CP_ACP,0,user,-1,NULL,0,NULL,NULL);
    if (!bytes) return GetLastError();
    DWORD available=*capacity;
    *capacity=bytes;
    if (available<(DWORD)bytes) return status_code(WN_MORE_DATA);
    return WideCharToMultiByte(CP_ACP,0,user,-1,out,bytes,NULL,NULL) ? WN_SUCCESS : GetLastError();
}
