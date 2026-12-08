#include <windows.h>
#include <shlobj.h>

__declspec(dllimport) BOOL WINAPI TestILIsEqual(PCIDLIST_ABSOLUTE,PCIDLIST_ABSOLUTE);
__declspec(dllimport) BOOL WINAPI TestILIsParent(PCIDLIST_ABSOLUTE,PCIDLIST_ABSOLUTE,BOOL);
__declspec(dllimport) PUIDLIST_RELATIVE WINAPI TestILFindChild(PCIDLIST_ABSOLUTE,PCIDLIST_ABSOLUTE);
__declspec(dllimport) PIDLIST_ABSOLUTE WINAPI SHSimpleIDListFromPath(LPCWSTR);

static const BYTE my_computer[]={20,0,0x1f,0,
    0xe0,0x4f,0xd0,0x20,0xea,0x3a,0x69,0x10,0xa2,0xd8,0x08,0x00,0x2b,0x30,0x30,0x9d};
static void copy(BYTE *to,const BYTE *from,UINT bytes)
{
    for (UINT i=0;i<bytes;++i) to[i]=from[i];
}

void start(void)
{
    HMODULE shell=GetModuleHandleW(L"shell32.dll");
    FARPROC named=GetProcAddress(shell,"ILIsEqual");
    if (!named || GetProcAddress(shell,(LPCSTR)(UINT_PTR)21)!=named)
        ExitProcess(1);

    PIDLIST_ABSOLUTE a=SHSimpleIDListFromPath(L"C:\\Root\\Ä日本.txt");
    PIDLIST_ABSOLUTE b=SHSimpleIDListFromPath(L"c:\\rOot\\ä日本.TXT");
    PIDLIST_ABSOLUTE other=SHSimpleIDListFromPath(L"C:\\Root\\Ä日本語.txt");
    PIDLIST_ABSOLUTE drive=SHSimpleIDListFromPath(L"D:\\Root\\Ä日本.txt");
    PIDLIST_ABSOLUTE ancestor=SHSimpleIDListFromPath(L"C:\\Root\\");
    if (!a || !b || !other || !drive || !ancestor) ExitProcess(2);
    PUITEMID_CHILD last=ILFindLastID((PCUIDLIST_RELATIVE)b);
    BYTE *metadata=(BYTE *)last;
    metadata[4]=123;  /* FileStruct size, not identity */
    metadata[6]=99;
    metadata[14]='!'; /* Short ANSI rendering differs; long Unicode name drives identity */
    if (!TestILIsEqual(a,b) || !TestILIsEqual(b,a) || TestILIsEqual(a,other) ||
        TestILIsEqual(a,drive) || TestILIsEqual(a,ancestor) || TestILIsEqual(a,NULL)) ExitProcess(3);

    UINT size=ILGetSize((PCUIDLIST_RELATIVE)a);
    BYTE wrapped[1024];
    if (!size || sizeof(my_computer)+size>sizeof(wrapped)) ExitProcess(4);
    copy(wrapped,my_computer,sizeof(my_computer));
    copy(wrapped+sizeof(my_computer),(const BYTE *)a,size);
    if (!TestILIsEqual(a,(PCIDLIST_ABSOLUTE)wrapped)) ExitProcess(5);

    PIDLIST_ABSOLUTE prefix=SHSimpleIDListFromPath(L"C:\\Roo\\");
    PIDLIST_ABSOLUTE folder=SHSimpleIDListFromPath(L"C:\\Root\\ÄFoLdEr\\");
    PIDLIST_ABSOLUTE deep=SHSimpleIDListFromPath(L"c:\\root\\äfolder\\Child.txt");
    PIDLIST_ABSOLUTE under_file=SHSimpleIDListFromPath(L"C:\\Root\\Ä日本.txt\\Contained.txt");
    PIDLIST_ABSOLUTE drive_root=SHSimpleIDListFromPath(L"C:\\");
    if (!prefix || !folder || !deep || !under_file || !drive_root) ExitProcess(9);
    PCIDLIST_ABSOLUTE wrap=(PCIDLIST_ABSOLUTE)wrapped;
    PUIDLIST_RELATIVE deep_folder=ILGetNext(ILGetNext((PCUIDLIST_RELATIVE)deep));
    PUIDLIST_RELATIVE deep_leaf=ILGetNext(deep_folder);
    PUIDLIST_RELATIVE b_leaf=ILGetNext(ILGetNext((PCUIDLIST_RELATIVE)b));
    if (!TestILIsParent(ancestor,b,TRUE) || TestILFindChild(ancestor,b)!=b_leaf ||
        !TestILIsParent(ancestor,deep,FALSE) || TestILIsParent(ancestor,deep,TRUE) ||
        TestILFindChild(ancestor,deep)!=deep_folder || !TestILIsParent(folder,deep,TRUE) ||
        TestILFindChild(folder,deep)!=deep_leaf || TestILFindChild(prefix,b) ||
        TestILFindChild(ancestor,drive) || TestILFindChild(a,ancestor) ||
        TestILFindChild(a,under_file) || TestILFindChild(NULL,b)!=(PUIDLIST_RELATIVE)b ||
        TestILIsParent(NULL,b,FALSE) || TestILIsParent(b,NULL,FALSE) ||
        !TestILIsParent(a,wrap,FALSE) || TestILIsParent(a,wrap,TRUE) ||
        TestILFindChild(a,wrap)!=(PUIDLIST_RELATIVE)(wrapped+sizeof(my_computer)+size-2) ||
        TestILFindChild(ancestor,wrap)!=(PUIDLIST_RELATIVE)(wrapped+sizeof(my_computer)+
            ((const BYTE *)ILFindLastID((PCUIDLIST_RELATIVE)a)-(const BYTE *)a))) ExitProcess(10);

    if (GetProcAddress(shell,(LPCSTR)(UINT_PTR)23)!=GetProcAddress(shell,"ILIsParent") ||
        GetProcAddress(shell,(LPCSTR)(UINT_PTR)24)!=GetProcAddress(shell,"ILFindChild")) ExitProcess(11);
    wrapped[4]^=8;
    if (TestILIsEqual(a,(PCIDLIST_ABSOLUTE)wrapped) ||
        TestILIsEqual((PCIDLIST_ABSOLUTE)wrapped,(PCIDLIST_ABSOLUTE)wrapped)) ExitProcess(6);

    PCIDLIST_ABSOLUTE relative_a=(PCIDLIST_ABSOLUTE)((const BYTE *)a+25);
    PCIDLIST_ABSOLUTE relative_b=(PCIDLIST_ABSOLUTE)((const BYTE *)b+25);
    PCIDLIST_ABSOLUTE relative_d=(PCIDLIST_ABSOLUTE)((const BYTE *)drive+25);
    if (!TestILIsEqual(relative_a,relative_b) || !TestILIsEqual(relative_b,relative_d) ||
        TestILIsEqual(a,relative_a)) ExitProcess(7);

    BYTE desktop[]={0,0}, another_desktop[]={0,0,123}, invalid[]={1,0,0,0};
    BYTE computer[sizeof(my_computer)+2], another_computer[sizeof(computer)];
    copy(computer,my_computer,sizeof(my_computer));
    computer[sizeof(my_computer)]=computer[sizeof(my_computer)+1]=0;
    copy(another_computer,computer,sizeof(computer));
    another_computer[3]=0x76;
    if (!TestILIsEqual((PCIDLIST_ABSOLUTE)desktop,(PCIDLIST_ABSOLUTE)another_desktop) ||
        !TestILIsEqual((PCIDLIST_ABSOLUTE)computer,(PCIDLIST_ABSOLUTE)another_computer) ||
        TestILIsEqual((PCIDLIST_ABSOLUTE)desktop,(PCIDLIST_ABSOLUTE)computer) ||
        TestILIsEqual((PCIDLIST_ABSOLUTE)invalid,(PCIDLIST_ABSOLUTE)invalid) ||
        TestILIsEqual(NULL,NULL)) ExitProcess(8);


    PCIDLIST_ABSOLUTE desk=(PCIDLIST_ABSOLUTE)desktop,pc=(PCIDLIST_ABSOLUTE)computer;
    if (!TestILIsParent(desk,pc,TRUE) || !TestILIsParent(desk,drive_root,FALSE) ||
        TestILIsParent(desk,drive_root,TRUE) || !TestILIsParent(pc,drive_root,TRUE) ||
        TestILIsParent(pc,b,TRUE) || TestILFindChild(desk,pc)!=(PUIDLIST_RELATIVE)pc ||
        TestILFindChild(desk,b)!=(PUIDLIST_RELATIVE)b ||
        TestILFindChild(pc,b)!=(PUIDLIST_RELATIVE)b ||
        TestILFindChild(pc,(PCIDLIST_ABSOLUTE)wrapped) ||
        TestILFindChild(desk,(PCIDLIST_ABSOLUTE)invalid) ||
        TestILFindChild(a,a)!=(PUIDLIST_RELATIVE)ILGetNext(
            (PCUIDLIST_RELATIVE)ILFindLastID((PCUIDLIST_RELATIVE)a)) ||
        TestILFindChild(a,relative_a) ||
        TestILFindChild((PCIDLIST_ABSOLUTE)((const BYTE *)folder+25),
                        (PCIDLIST_ABSOLUTE)((const BYTE *)deep+25))!=deep_leaf ||
        !TestILIsParent((PCIDLIST_ABSOLUTE)((const BYTE *)folder+25),
                        (PCIDLIST_ABSOLUTE)((const BYTE *)deep+25),TRUE)) ExitProcess(12);

    ILFree((PIDLIST_RELATIVE)prefix);
    ILFree((PIDLIST_RELATIVE)folder);
    ILFree((PIDLIST_RELATIVE)deep);
    ILFree((PIDLIST_RELATIVE)under_file);
    ILFree((PIDLIST_RELATIVE)drive_root);
    ILFree((PIDLIST_RELATIVE)a);
    ILFree((PIDLIST_RELATIVE)b);
    ILFree((PIDLIST_RELATIVE)other);
    ILFree((PIDLIST_RELATIVE)drive);
    ILFree((PIDLIST_RELATIVE)ancestor);
    ExitProcess(42);
}
