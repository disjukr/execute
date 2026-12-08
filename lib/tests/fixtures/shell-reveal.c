#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) HRESULT WINAPI SHOpenFolderAndSelectItems(PCIDLIST_ABSOLUTE, UINT,
                                                               PCUITEMID_CHILD_ARRAY, DWORD);

static BYTE folder[80], child[30], other[30], absolute[100], sibling[100], outside[100], bad[30], virtual_root[80];

static BYTE *component(BYTE *item, BYTE type, const char *name)
{
    WORD size = 15;
    while (*name) item[size++-1] = *name++;
    item[0] = size;
    item[2] = type;
    return item + size;
}

static BYTE *drive(BYTE *item)
{
    item[0] = 25; item[2] = 0x23;
    item[3] = 'C'; item[4] = ':'; item[5] = '\\';
    return item + 25;
}

void start(void)
{
    LPCWSTR command = GetCommandLineW();
    while (*command) ++command;
    BOOL blocked = command[-1] == '0';
    BOOL refused = command[-1] == '1';
    HRESULT expected = blocked ? E_NOTIMPL : refused ? E_FAIL : S_OK;
    component(drive(folder), 0x31, "Tools");
    component(child, 0x32, "first.txt");
    component(other, 0x32, "second.txt");
    component(component(drive(absolute), 0x31, "Tools"), 0x32, "first.txt");
    component(component(drive(sibling), 0x31, "Toolset"), 0x32, "first.txt");
    component(component(component(drive(outside), 0x31, "Tools"), 0x31, "Nested"), 0x32, "first.txt");
    component(bad, 0x32, "..");
    drive(virtual_root);
    virtual_root[2] = 0x40;

    PCUITEMID_CHILD items[] = {(PCUITEMID_CHILD)child,(PCUITEMID_CHILD)other};
    if (SHOpenFolderAndSelectItems((PCIDLIST_ABSOLUTE)folder, 2, items, OFASI_EDIT) != expected)
        ExitProcess(1);
    if (SHOpenFolderAndSelectItems((PCIDLIST_ABSOLUTE)absolute, 0, NULL, OFASI_EDIT) != expected ||
        absolute[25 + 15 + 5] == 0) ExitProcess(2);
    items[0] = (PCUITEMID_CHILD)absolute;
    if (SHOpenFolderAndSelectItems((PCIDLIST_ABSOLUTE)folder, 1, items, 0) != expected) ExitProcess(3);
    items[0] = (PCUITEMID_CHILD)sibling;
    if (SHOpenFolderAndSelectItems((PCIDLIST_ABSOLUTE)folder, 1, items, 0) != E_INVALIDARG) ExitProcess(4);
    items[0] = (PCUITEMID_CHILD)outside;
    if (SHOpenFolderAndSelectItems((PCIDLIST_ABSOLUTE)folder, 1, items, 0) != E_INVALIDARG) ExitProcess(5);
    items[0] = (PCUITEMID_CHILD)bad;
    if (SHOpenFolderAndSelectItems((PCIDLIST_ABSOLUTE)folder, 1, items, 0) != E_INVALIDARG) ExitProcess(6);
    if (SHOpenFolderAndSelectItems(NULL, 0, NULL, 0) != E_INVALIDARG ||
        SHOpenFolderAndSelectItems((PCIDLIST_ABSOLUTE)virtual_root, 0, NULL, 0) != HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) ||
        SHOpenFolderAndSelectItems((PCIDLIST_ABSOLUTE)folder, 0, NULL, OFASI_OPENDESKTOP) != E_NOTIMPL)
        ExitProcess(7);
    ExitProcess(42);
}
