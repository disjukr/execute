#include <windows.h>
#include <dbghelp.h>

void start(void)
{
    HMODULE main=GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt=ImageNtHeader(main);
    if (!nt || nt->Signature!=IMAGE_NT_SIGNATURE || SymGetOptions()!=SYMOPT_UNDNAME ||
        SymSetOptions(SYMOPT_LOAD_LINES)!=SYMOPT_LOAD_LINES || SymGetOptions()!=SYMOPT_LOAD_LINES)
        ExitProcess(1);
    IMAGE_DATA_DIRECTORY dir=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    ULONG size=0;
    IMAGE_SECTION_HEADER *section=NULL;
    void *imports=ImageDirectoryEntryToDataEx(main,TRUE,IMAGE_DIRECTORY_ENTRY_IMPORT,&size,&section);
    if (!imports || size!=dir.Size || imports!=(BYTE *)main+dir.VirtualAddress || section ||
        ImageDirectoryEntryToData(main,TRUE,IMAGE_DIRECTORY_ENTRY_IMPORT,&size)!=imports)
        ExitProcess(2);
    if (ImageDirectoryEntryToData(main,TRUE,0xffff,&size) || size) ExitProcess(3);
    ExitProcess(42);
}
