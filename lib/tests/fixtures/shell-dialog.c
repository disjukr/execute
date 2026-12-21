#define COBJMACROS
#define UNICODE
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <shobjidl.h>

#define CHECK(value,code) do { if (!(value)) ExitProcess(code); } while (0)
static const GUID open_class={0xdc1c5a9c,0xe88a,0x4dde,{0xa5,0xa1,0x60,0xf8,0x2a,0x20,0xae,0xf7}};
static const GUID save_class={0xc0b4e2f3,0xba21,0x4773,{0x8d,0xba,0x33,0x5e,0xc9,0x46,0xeb,0x8b}};
static const GUID file_dialog={0x42f85136,0xdb7e,0x439c,{0x85,0xf1,0xe4,0x07,0x5d,0x13,0x5f,0xc8}};
static const GUID open_iid={0xd57c7288,0xd4ad,0x4768,{0xbe,0x02,0x9d,0x96,0x95,0x32,0xd9,0x60}};
static const COMDLG_FILTERSPEC types[]={
    {L"Text documents (*.txt)",L"*.txt"},{L"All files (*.*)",L"*.*"}
};

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    if (!a) return FALSE;
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}

#include "shell-dialog-events.h"
static void pick(HWND window,BOOL save,BOOL folders,LPCWSTR expected,UINT code)
{
    IFileDialog *dialog=NULL;
    CHECK(CoCreateInstance(save ? &save_class : &open_class,NULL,CLSCTX_INPROC_SERVER,
        &file_dialog,(void **)&dialog)==S_OK && dialog,code);
    if (folders) {
        FILEOPENDIALOGOPTIONS options;
        CHECK(IFileDialog_GetOptions(dialog,&options)==S_OK,code+1);
        CHECK(IFileDialog_SetOptions(dialog,options|FOS_PICKFOLDERS)==S_OK,code+2);
    } else CHECK(IFileDialog_SetFileTypes(dialog,ARRAYSIZE(types),types)==S_OK,code+1);
    if (save) {
        CHECK(IFileDialog_SetDefaultExtension(dialog,L"txt")==S_OK,code+2);
        CHECK(IFileDialog_SetFileName(dialog,L"Notes.txt")==S_OK,code+3);
    }
    HRESULT hr=save ? show_events(dialog,window,FALSE,FALSE) : IFileDialog_Show(dialog,window);
    if (!expected) CHECK(hr==HRESULT_FROM_WIN32(ERROR_CANCELLED),code+4);
    else {
        CHECK(hr==S_OK,code+4);
        IShellItem *item=NULL;
        CHECK(IFileDialog_GetResult(dialog,&item)==S_OK && item,code+5);
        LPWSTR path=NULL;
        CHECK(IShellItem_GetDisplayName(item,SIGDN_FILESYSPATH,&path)==S_OK,code+6);
        CHECK(same(path,expected),code+7);
        CoTaskMemFree(path);
        IShellItem_Release(item);
        if (!save && !folders) {
            UINT index=0;
            CHECK(IFileDialog_GetFileTypeIndex(dialog,&index)==S_OK && index==2,code+8);
        }
    }
    IFileDialog_Release(dialog);
}

static void multiple(HWND window)
{
    IFileOpenDialog *open=NULL;
    CHECK(CoCreateInstance(&open_class,NULL,CLSCTX_INPROC_SERVER,&open_iid,(void **)&open)==S_OK,60);
    FILEOPENDIALOGOPTIONS options;
    CHECK(IFileOpenDialog_GetOptions(open,&options)==S_OK,61);
    CHECK(IFileOpenDialog_SetOptions(open,options|FOS_ALLOWMULTISELECT)==S_OK,62);
    CHECK(IFileOpenDialog_SetFileTypes(open,ARRAYSIZE(types),types)==S_OK,63);
    CHECK(show_events((IFileDialog *)open,window,TRUE,FALSE)==S_OK,63);
    IShellItem *item=NULL,*items[3]={0};
    CHECK(IFileOpenDialog_GetResult(open,&item)==E_UNEXPECTED && !item,64);
    IShellItemArray *array;
    CHECK(IFileOpenDialog_GetResults(open,&array)==S_OK,65);
    IFileOpenDialog_Release(open);
    DWORD count=0;
    CHECK(IShellItemArray_GetCount(array,&count)==S_OK && count==3,66);
    CHECK(IShellItemArray_GetItemAt(array,2,&item)==S_OK,67);
    IEnumShellItems *list,*clone;
    CHECK(IShellItemArray_EnumItems(array,&list)==S_OK,68);
    IShellItemArray_Release(array);
    CHECK(IEnumShellItems_Skip(list,1)==S_OK && IEnumShellItems_Clone(list,&clone)==S_OK,69);
    CHECK(IEnumShellItems_Reset(list)==S_OK && IEnumShellItems_Next(list,3,items,&count)==S_OK && count==3,70);
    CHECK(items[2]==item && IEnumShellItems_Skip(list,1)==S_FALSE,71);
    IShellItem_Release(item);
    for (UINT i=0;i<3;i++) {
        WCHAR *name;
        CHECK(IShellItem_GetDisplayName(items[i],SIGDN_FILESYSPATH,&name)==S_OK,72);
        const WCHAR prefix[]=L"C:\\Sample\\Pictures\\";
        for (UINT j=0;j<ARRAYSIZE(prefix)-1;j++) CHECK(name[j]==prefix[j],73);
        CHECK(name[ARRAYSIZE(prefix)-1]==L'1'+i,74);
        CoTaskMemFree(name);
        IShellItem_Release(items[i]);
    }
    CHECK(IEnumShellItems_Next(clone,3,items,&count)==S_FALSE && count==2,75);
    IShellItem_Release(items[0]);
    IShellItem_Release(items[1]);
    IEnumShellItems_Release(clone);
    IEnumShellItems_Release(list);
}

static LRESULT CALLBACK procedure(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    return DefWindowProcW(hwnd,msg,w,l);
}
void start(void)
{
    CHECK(SUCCEEDED(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED)),1);
    HINSTANCE instance=GetModuleHandleW(NULL);
    WNDCLASSW cls={.lpfnWndProc=procedure,.hInstance=instance,.lpszClassName=L"FileDialogOwner"};
    CHECK(RegisterClassW(&cls),2);
    HWND owner=CreateWindowW(cls.lpszClassName,L"Common dialogs",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        32,32,360,200,NULL,NULL,instance,NULL);
    CHECK(owner,3);
    pick(owner,FALSE,FALSE,L"C:\\Sample\\Example.csv",10);
    pick(owner,TRUE,FALSE,L"C:\\Sample\\Notes.txt",20);
    pick(owner,FALSE,TRUE,L"C:\\Sample\\Documents",30);
    multiple(owner);
    IFileDialog *close;
    CHECK(CoCreateInstance(&open_class,NULL,CLSCTX_INPROC_SERVER,&file_dialog,(void **)&close)==S_OK,76);
    CHECK(IFileDialog_SetFileTypes(close,ARRAYSIZE(types),types)==S_OK,77);
    CHECK(show_events(close,owner,FALSE,TRUE)==E_ABORT,78);
    IFileDialog_Release(close);
    pick(owner,FALSE,FALSE,NULL,50);
    DestroyWindow(owner);
    CoUninitialize();
    ExitProcess(42);
}
