#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) int __cdecl _cputs(const char *);
static const GUID iid_shell_item={0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
static const WCHAR first[]=L"C:\\Tools\\日本.txt";
static const WCHAR moved[]=L"C:\\TOOLS\\ASCII.TXT";

void start(void)
{
    const WCHAR *mode=GetCommandLineW();
    while (*mode) ++mode;
    if (mode[-1]!=L'0') {
        SHAddToRecentDocs(SHARD_PATHW,first);
        SHAddToRecentDocs(SHARD_PATHA,"C:\\Tools\\ascii.txt");
        SHAddToRecentDocs(SHARD_PATHW,moved);
        SHAddToRecentDocs(SHARD_PATHW,L"C:\\Tools\\missing.txt");
        SHAddToRecentDocs(SHARD_PATHW,L"C:\\Tools");
        SHAddToRecentDocs(SHARD_PATHW,L"C:\\Tools\\..\\escape.txt");
        SHAddToRecentDocs(SHARD_PATHW,L"\\\\server\\path\\test.txt");
        SHAddToRecentDocs(SHARD_PATHW,L"C:\\Tools\\CON.txt");
        SHAddToRecentDocs(SHARD_LINK,first); /* Real shortcut is not accepted as a string. */

        PIDLIST_ABSOLUTE pidl=NULL;
        if (SHParseDisplayName(first,NULL,&pidl,0,NULL)!=S_OK || !pidl) ExitProcess(1);
        SHAddToRecentDocs(SHARD_PIDL,pidl);
        SHARDAPPIDINFOIDLIST app_pidl={pidl,L"Execute.Test.App"};
        SHAddToRecentDocs(SHARD_APPIDINFOIDLIST,&app_pidl);
        if (!HeapFree(GetProcessHeap(),0,pidl)) ExitProcess(2);
        IShellItem *item=NULL;
        if (SHCreateItemFromParsingName(first,NULL,&iid_shell_item,(void **)&item)!=S_OK || !item)
            ExitProcess(3);
        SHARDAPPIDINFO app_item={item,L"EXECUTE.TEST.APP"};
        SHAddToRecentDocs(SHARD_APPIDINFO,&app_item);
        SHAddToRecentDocs(SHARD_SHELLITEM,item);
        IShellItem_Release(item);
    } else {
        SHAddToRecentDocs(SHARD_PATHW,L"C:\\Tools\\isolated.txt");
    }
    SHAddToRecentDocs(SHARD_PATHW,NULL);
    _cputs("DONE");
    ExitProcess(42);
}
