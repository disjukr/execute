#include <windows.h>
#define CHECK(test, n) do { if (!(test)) ExitProcess(n); } while (0)
void WINAPI start(void)
{
    WCHAR text[64];
    if (GetCommandLineW()[0]==L'B') {
        CHECK(!LoadStringW(NULL,4,text,ARRAYSIZE(text)),71);
        CHECK(!FindResourceW(NULL,MAKEINTRESOURCEW(1),RT_MENU),72);
        ExitProcess(42);
    }
    if (GetCommandLineW()[0]==L'F') {
        for (int i=0;i<12;i++)
            CHECK(LoadStringW(NULL,4,text,ARRAYSIZE(text))==5 && text[0]==0xc81c && text[4]==0xc74c,73);
        CHECK(!FindResourceExW(NULL,RT_STRING,MAKEINTRESOURCEW(1),0x0409),74);
        ExitProcess(42);
    }
    CHECK(LoadStringW(NULL,4,text,ARRAYSIZE(text))==8 && text[0]==L'U' && text[7]==L'd',10);
    LPCWSTR ptr=NULL;
    CHECK(LoadStringW(NULL,4,(WCHAR *)&ptr,0)==8 && ptr && ptr[0]==L'U' && ptr[7]==L'd',11);
    HRSRC en=FindResourceExW(NULL,RT_MENU,MAKEINTRESOURCEW(1),0x0409);
    CHECK(en && SizeofResource(NULL,en)>10,12);
    const BYTE *menu=LockResource(LoadResource(NULL,en));
    CHECK(menu && menu[4]==0x10 && menu[6]=='&' && menu[8]=='F',13);
    HRSRC ko=FindResourceExW(NULL,RT_STRING,MAKEINTRESOURCEW(1),0x0412);
    CHECK(ko && ko!=en && SizeofResource(NULL,ko)>20,14);
    const WCHAR *strings=LockResource(LoadResource(NULL,ko));
    CHECK(strings,15);
    for (UINT i=0;i<4;++i) strings+=1+*strings;
    CHECK(*strings==5 && strings[1]==0xc81c && strings[5]==0xc74c,16);
    CHECK(!FindResourceExW(NULL,RT_MENU,MAKEINTRESOURCEW(1),0x0407),17);
    HMENU loaded=LoadMenuW(NULL,MAKEINTRESOURCEW(1));
    HMENU first=loaded ? GetSubMenu(loaded,0) : NULL;
    CHECK(first && GetMenuItemID(first,0)==1,18);
    CHECK(LoadAcceleratorsW(NULL,L"GLOBALACC") && LoadAcceleratorsW(NULL,L"MAINACC"),19);

    HMODULE first_dll=LoadLibraryW(L"C:\\MUI\\first\\first.dll");
    HMODULE second_dll=LoadLibraryW(L"C:\\MUI\\second\\second.dll");
    CHECK(first_dll && second_dll && first_dll!=second_dll,20);
    HRSRC first_resource=FindResourceExW(first_dll,RT_STRING,MAKEINTRESOURCEW(1),0x0409);
    HRSRC second_resource=FindResourceExW(second_dll,RT_STRING,MAKEINTRESOURCEW(1),0x0409);
    CHECK(first_resource && second_resource && first_resource!=second_resource,21);
    CHECK(SizeofResource(first_dll,first_resource) && SizeofResource(second_dll,second_resource),22);
    CHECK(LoadStringW(second_dll,4,text,ARRAYSIZE(text))==6 && text[0]==L'S' && text[5]==L'd',23);
    CHECK(LoadStringW(first_dll,4,text,ARRAYSIZE(text))==5 && text[0]==L'F' && text[4]==L't',24);
    CHECK(LoadStringW(NULL,4,text,ARRAYSIZE(text))==8 && text[0]==L'U' && text[7]==L'd',25);
    const DWORD flags=FORMAT_MESSAGE_FROM_HMODULE|FORMAT_MESSAGE_IGNORE_INSERTS;
    CHECK(FormatMessageW(flags,first_dll,42,0x409,text,ARRAYSIZE(text),NULL)==5 &&
          text[0]==L'F' && text[4]==L't',26);
    CHECK(FormatMessageW(flags,second_dll,42,0,text,ARRAYSIZE(text),NULL)==6 &&
          text[0]==L'S' && text[5]==L'd',27);
    CHECK(!FormatMessageW(flags,first_dll,42,0x412,text,ARRAYSIZE(text),NULL),28);
    CHECK(!FormatMessageW(flags,second_dll,43,0,text,ARRAYSIZE(text),NULL),29);
    const DWORD system=FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS;
    WCHAR *message=NULL;
    CHECK(FormatMessageW(system|FORMAT_MESSAGE_ALLOCATE_BUFFER,NULL,ERROR_MOD_NOT_FOUND,LANG_USER_DEFAULT,
                         (LPWSTR)&message,0,NULL)>0 && message && *message,30);
    CHECK(!LocalFree(message),31);
    CHECK(FormatMessageW(system,NULL,ERROR_MOD_NOT_FOUND,LANG_SYSTEM_DEFAULT,text,ARRAYSIZE(text),NULL)>0,32);
    CHECK(!FormatMessageW(system,NULL,ERROR_MOD_NOT_FOUND,0x412,text,ARRAYSIZE(text),NULL),33);
    ExitProcess(42);
}
