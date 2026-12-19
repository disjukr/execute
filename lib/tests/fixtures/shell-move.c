/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define INITGUID
#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#include <shobjidl.h>
#include <shlobj.h>

static LONG references=1;
static int before,after;
static HRESULT result;
static ULONG WINAPI addref(IFileOperationProgressSink *sink) { return ++references; }
static ULONG WINAPI release(IFileOperationProgressSink *sink) { return --references; }
static HRESULT WINAPI query(IFileOperationProgressSink *sink,REFIID iid,void **out)
{
    *out=NULL;
    if (!InlineIsEqualGUID(iid,&IID_IUnknown) && !InlineIsEqualGUID(iid,&IID_IFileOperationProgressSink))
        return E_NOINTERFACE;
    *out=sink;
    addref(sink);
    return S_OK;
}
static HRESULT WINAPI pre_move(IFileOperationProgressSink *sink,DWORD flags,IShellItem *source,
                                IShellItem *folder,LPCWSTR name)
{
    if (!source || !folder || !name || before!=after) ExitProcess(21);
    before++;
    return S_OK;
}
static HRESULT WINAPI post_move(IFileOperationProgressSink *sink,DWORD flags,IShellItem *source,
                                 IShellItem *folder,LPCWSTR name,HRESULT hr,IShellItem *created)
{
    if (!source || !folder || !name || before!=after+1 || !!created!=SUCCEEDED(hr)) ExitProcess(22);
    after++;
    result=hr;
    return S_OK;
}
static IFileOperationProgressSinkVtbl methods={
    .QueryInterface=query,.AddRef=addref,.Release=release,.PreMoveItem=pre_move,.PostMoveItem=post_move,
};
static IFileOperationProgressSink sink={&methods};
static BOOL file_size(const WCHAR *path,ULONG size)
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    return GetFileAttributesExW(path,GetFileExInfoStandard,&data) &&
        !data.nFileSizeHigh && data.nFileSizeLow==size;
}

void start(void)
{
    HMODULE ole=LoadLibraryW(L"ole32.dll"),shell=LoadLibraryW(L"shell32.dll");
#define LOAD(module,name) __typeof__(&name) p##name=(void *)GetProcAddress(module,#name); if (!p##name) ExitProcess(1)
    LOAD(ole,CoInitializeEx);
    LOAD(ole,CoUninitialize);
    LOAD(ole,CoCreateInstance);
    LOAD(shell,SHCreateItemFromParsingName);
    if (FAILED(pCoInitializeEx(NULL,COINIT_APARTMENTTHREADED))) ExitProcess(2);
    IFileOperation *ops;
    if (pCoCreateInstance(&CLSID_FileOperation,NULL,CLSCTX_INPROC_SERVER,&IID_IFileOperation,(void **)&ops))
        ExitProcess(3);
    IShellItem *folder,*source;
    if (pSHCreateItemFromParsingName(L"C:\\Apps",NULL,&IID_IShellItem,(void **)&folder) ||
        pSHCreateItemFromParsingName(L"C:\\Apps\\Gpu-A.dat",NULL,&IID_IShellItem,(void **)&source))
        ExitProcess(4);
    BOOL aborted;
    if (IFileOperation_SetOperationFlags(ops,FOF_NO_UI|FOF_NOCOPYSECURITYATTRIBS|FOFX_EARLYFAILURE) ||
        IFileOperation_MoveItem(ops,source,folder,L"..\\outside.dat",&sink) || references!=2 ||
        SUCCEEDED(IFileOperation_PerformOperations(ops)) || SUCCEEDED(result) ||
        IFileOperation_GetAnyOperationsAborted(ops,&aborted) || !aborted ||
        references!=1 || before!=1 || after!=1 || !file_size(L"C:\\Apps\\Gpu-A.dat",3)) ExitProcess(5);
    if (IFileOperation_SetOperationFlags(ops,FOFX_EARLYFAILURE) ||
        IFileOperation_MoveItem(ops,source,folder,L"Gpu-B.dat",&sink) ||
        SUCCEEDED(IFileOperation_PerformOperations(ops)) || SUCCEEDED(result) ||
        !file_size(L"C:\\Apps\\Gpu-A.dat",3) || !file_size(L"C:\\Apps\\Gpu-B.dat",4))
        ExitProcess(6);
    WCHAR name[]=L"한글.txt";
    if (IFileOperation_SetOperationFlags(ops,FOF_NO_UI|FOF_NOCOPYSECURITYATTRIBS|FOFX_EARLYFAILURE) ||
        IFileOperation_MoveItem(ops,source,folder,name,&sink)) ExitProcess(7);
    name[0]='X';
    IShellItem_Release(source);
    IShellItem_Release(folder);
    if (!file_size(L"C:\\Apps\\Gpu-A.dat",3) || IFileOperation_PerformOperations(ops) ||
        FAILED(result) || IFileOperation_GetAnyOperationsAborted(ops,&aborted) || aborted ||
        references!=1 || before!=3 || after!=3 ||
        GetFileAttributesW(L"C:\\Apps\\Gpu-A.dat")!=INVALID_FILE_ATTRIBUTES ||
        !file_size(L"C:\\Apps\\한글.txt",3)) ExitProcess(8);
    if (IFileOperation_Release(ops)) ExitProcess(9);
    pCoUninitialize();
    ExitProcess(42);
}
