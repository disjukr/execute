#define COBJMACROS
#define UNICODE
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <shobjidl.h>

#define CHECK(value,code) do { if (!(value)) ExitProcess(code); } while (0)
static const GUID open_class={0xdc1c5a9c,0xe88a,0x4dde,{0xa5,0xa1,0x60,0xf8,0x2a,0x20,0xae,0xf7}};
static const GUID save_class={0xc0b4e2f3,0xba21,0x4773,{0x8d,0xba,0x33,0x5e,0xc9,0x46,0xeb,0x8b}};
static const GUID file_dialog={0x42f85136,0xdb7e,0x439c,{0x85,0xf1,0xe4,0x07,0x5d,0x13,0x5f,0xc8}};
static const COMDLG_FILTERSPEC types[]={
    {L"Text documents (*.txt)",L"*.txt"},{L"All files (*.*)",L"*.*"}
};

static BOOL same(LPCWSTR a,LPCWSTR b)
{
    if (!a) return FALSE;
    do { if (*a!=*b++) return FALSE; } while (*a++);
    return TRUE;
}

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
    HRESULT hr=IFileDialog_Show(dialog,window);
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
    pick(owner,FALSE,FALSE,NULL,50);
    DestroyWindow(owner);
    CoUninitialize();
    ExitProcess(42);
}
