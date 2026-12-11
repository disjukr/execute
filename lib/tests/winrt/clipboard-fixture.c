#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)
static HWND clipboard_owner;
static void put_text(WCHAR letter)
{
    HGLOBAL payload=GlobalAlloc(GMEM_MOVEABLE,2*sizeof(WCHAR));
    WCHAR *text=payload ? GlobalLock(payload) : NULL;
    CHECK(text,31);
    text[0]=letter; text[1]=0;
    GlobalUnlock(payload);
    CHECK(OpenClipboard(clipboard_owner) && EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,payload) && CloseClipboard(),32);
}

void WINAPI start(void)
{
    WNDCLASSW cls={.lpfnWndProc=DefWindowProcW,.lpszClassName=L"OLE Clipboard Owner"};
    CHECK(RegisterClassW(&cls),30);
    clipboard_owner=CreateWindowExW(0,cls.lpszClassName,NULL,WS_POPUP,12,12,100,80,NULL,NULL,NULL,NULL);
    CHECK(clipboard_owner,33);
    IDataObject *snapshot=(void *)1;
    CHECK(OleGetClipboard(&snapshot)==CO_E_NOTINITIALIZED && !snapshot,10);
    CHECK(OleInitialize(NULL)==S_OK && OleInitialize(NULL)==S_FALSE,11);
    CHECK(OpenClipboard(NULL) && EmptyClipboard() && CloseClipboard(),12);
    CHECK(OleGetClipboard(&snapshot)==S_OK && snapshot,13);
    IEnumFORMATETC *formats=NULL;
    FORMATETC format;
    CHECK(IDataObject_EnumFormatEtc(snapshot,DATADIR_GET,&formats)==S_OK &&
          IEnumFORMATETC_Next(formats,1,&format,NULL)==S_FALSE,14);
    CHECK(IEnumFORMATETC_Reset(formats)==S_OK && IEnumFORMATETC_Next(formats,1,&format,NULL)==S_FALSE,15);
    IEnumFORMATETC_Release(formats);
    IDataObject_Release(snapshot);

    put_text(0x03b2);
    CHECK(OleGetClipboard(&snapshot)==S_OK && snapshot,16);
    put_text(0x03b3);
    CHECK(IDataObject_EnumFormatEtc(snapshot,DATADIR_GET,&formats)==S_OK &&
          IEnumFORMATETC_Next(formats,1,&format,NULL)==S_OK && format.cfFormat==CF_UNICODETEXT &&
          IEnumFORMATETC_Next(formats,1,&format,NULL)==S_FALSE,17);
    IEnumFORMATETC_Release(formats);
    STGMEDIUM medium;
    CHECK(IDataObject_QueryGetData(snapshot,&format)==S_OK &&
          IDataObject_GetData(snapshot,&format,&medium)==S_OK && medium.tymed==TYMED_HGLOBAL,18);
    WCHAR *first=GlobalLock(medium.hGlobal);
    CHECK(first && first[0]==0x03b2 && !first[1],19);
    GlobalUnlock(medium.hGlobal);
    ReleaseStgMedium(&medium);
    CHECK(medium.tymed==TYMED_NULL,20);
    IDataObject_Release(snapshot);
    OleUninitialize();
    CHECK(OleGetClipboard(&snapshot)==S_OK && snapshot,21);
    IDataObject_Release(snapshot);
    OleUninitialize();
    CHECK(OleGetClipboard(&snapshot)==CO_E_NOTINITIALIZED && !snapshot,22);
    ExitProcess(42);
}
