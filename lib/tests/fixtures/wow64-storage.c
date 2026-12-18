/* SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <ole2.h>

static const WCHAR path[]=L"C:\\Apps\\compound.stg";
static const DWORD rw=STGM_READWRITE|STGM_SHARE_EXCLUSIVE;
static const DWORD ro=STGM_READ|STGM_SHARE_EXCLUSIVE;
static BYTE content[4961],result[sizeof(content)];

static void check_locks(void)
{
    HANDLE a=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,3,NULL,CREATE_ALWAYS,0,NULL);
    HANDLE b=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,3,NULL,OPEN_EXISTING,0,NULL);
    struct { OVERLAPPED io; DWORD guard; } request={.io={.Offset=31,.OffsetHigh=2},.guard=0x12345678};
    OVERLAPPED *io=&request.io;
    DWORD flags=LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY;
    if (a==INVALID_HANDLE_VALUE || b==INVALID_HANDLE_VALUE ||
        !(io->hEvent=CreateEventW(NULL,FALSE,FALSE,NULL)) ||
        !LockFileEx(a,flags,0,9,0,io) || io->Internal || io->InternalHigh ||
        WaitForSingleObject(io->hEvent,0)!=WAIT_OBJECT_0 ||
        LockFileEx(b,flags,0,9,0,io) || GetLastError()!=ERROR_LOCK_VIOLATION || !io->Internal ||
        !UnlockFileEx(a,0,9,0,io) || io->Internal || request.guard!=0x12345678 ||
        io->OffsetHigh!=2 || io->Offset!=31) ExitProcess(200);
    CloseHandle(io->hEvent);
    CloseHandle(b);
    CloseHandle(a);
}

static void write_data(IStorage *storage,BYTE value)
{
    IStream *stream;
    ULONG n;
    for (DWORD i=0;i<sizeof(content);i++) content[i]=(BYTE)(value+i);
    if (IStorage_CreateStream(storage,L"문서Data",STGM_CREATE|rw,0,0,&stream) ||
        IStream_Write(stream,content,sizeof(content),&n) || n!=sizeof(content)) ExitProcess(201);
    IStream_Release(stream);
}

static void verify(IStorage *storage,BYTE value)
{
    IStream *stream;
    ULONG n;
    if (IStorage_OpenStream(storage,L"문서DATA",NULL,ro,0,&stream) ||
        IStream_Read(stream,result,sizeof(result),&n) || n!=sizeof(result)) ExitProcess(202);
    for (DWORD i=0;i<n;i++) if (result[i]!=(BYTE)(value+i)) ExitProcess(203);
    IStream_Release(stream);
}

void start(void)
{
    HMODULE dll=LoadLibraryW(L"ole32.dll");
    if (!dll) ExitProcess(204);
    HRESULT (WINAPI *create)(LPCOLESTR,DWORD,DWORD,IStorage **)=(void *)GetProcAddress(dll,"StgCreateDocfile");
    HRESULT (WINAPI *open)(LPCOLESTR,IStorage *,DWORD,SNB,DWORD,IStorage **)=(void *)GetProcAddress(dll,"StgOpenStorage");
    HRESULT (WINAPI *is_storage)(LPCOLESTR)=(void *)GetProcAddress(dll,"StgIsStorageFile");
    IStorage *storage;
    if (!create || !open || !is_storage) ExitProcess(205);
    check_locks();
    if (is_storage(path)!=S_FALSE || create(path,rw,1,&storage)!=STG_E_INVALIDPARAMETER ||
        create(path,rw|STGM_CREATE,0,&storage)!=S_OK) ExitProcess(206);
    write_data(storage,11);
    if (IStorage_Commit(storage,STGC_DEFAULT)) ExitProcess(207);
    IStorage_Release(storage);
    const DWORD shared=STGM_READ|STGM_SHARE_DENY_NONE|STGM_TRANSACTED;
    if (open(path,NULL,shared,NULL,0,&storage)) ExitProcess(213);
    verify(storage,11);
    IStorage_Release(storage);
    if (open(path,NULL,STGM_READ|STGM_PRIORITY,NULL,0,&storage)) ExitProcess(215);
    verify(storage,11);
    IStorage_Release(storage);
    if (is_storage(path)!=S_OK || open(path,NULL,rw|STGM_TRANSACTED,NULL,0,&storage)) ExitProcess(208);
    verify(storage,11);
    write_data(storage,13);
    if (IStorage_Revert(storage)) ExitProcess(209);
    verify(storage,11);
    write_data(storage,17);
    if (IStorage_Commit(storage,STGC_DEFAULT)) ExitProcess(210);
    IStorage_Release(storage);
    if (open(path,NULL,shared,NULL,0,&storage)) ExitProcess(214);
    verify(storage,17);
    IStorage_Release(storage);
    /* A lock outside the requested sectors may overlap a speculative
     * read. It must not turn an otherwise valid file into a read fault. */
    HANDLE other=CreateFileW(path,GENERIC_READ,3,NULL,OPEN_EXISTING,0,NULL);
    OVERLAPPED range={.Offset=65536};
    DWORD flags=LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY;
    if (other==INVALID_HANDLE_VALUE || !LockFileEx(other,flags,0,16,0,&range)) ExitProcess(217);
    if (open(path,NULL,STGM_READ|STGM_PRIORITY,NULL,0,&storage)) ExitProcess(216);
    verify(storage,17);
    IStorage_Release(storage);
    if (!UnlockFileEx(other,0,16,0,&range)) ExitProcess(218);
    CloseHandle(other);
    if (open(path,NULL,ro,NULL,0,&storage)) ExitProcess(211);
    verify(storage,17);
    IStorage_Release(storage);
    if (create(NULL,STGM_CREATE|rw|STGM_DELETEONRELEASE,0,&storage)) ExitProcess(212);
    write_data(storage,19);
    verify(storage,19);
    IStorage_Release(storage);
    FreeLibrary(dll);
    ExitProcess(42);
}
