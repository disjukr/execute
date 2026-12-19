#include <windows.h>
#include <appmodel.h>

static BOOL equal(LPCWSTR a,LPCWSTR b)
{
    return a && !lstrcmpW(a,b);
}

void start(void)
{
    static const WCHAR name[]=L"Fixture.Package_1.2.3.4_x86__123456789abcd";
    static const WCHAR family[]=L"Fixture.Package_123456789abcd";
    static const WCHAR path[]=L"C:\\Apps\\Fixture";
    UINT32 size=0,count=0;
    if (GetCurrentPackageId(NULL,NULL)!=ERROR_INVALID_PARAMETER) ExitProcess(1);
    LONG status=GetCurrentPackageId(&size,NULL);
    if (status==APPMODEL_ERROR_NO_PACKAGE) {
        if (size || GetCurrentPackageInfo(0,&size,NULL,&count)!=status ||
            GetCurrentPackageFullName(&size,NULL)!=status) ExitProcess(2);
        ExitProcess(43);
    }
    if (status!=ERROR_INSUFFICIENT_BUFFER || size<=sizeof(PACKAGE_ID) || size>1024) ExitProcess(3);
    BYTE *allocation=VirtualAlloc(NULL,8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!allocation) ExitProcess(4);
    BYTE *bytes=allocation+4088;
    UINT32 short_size=size-1;
    if (GetCurrentPackageId(&short_size,bytes)!=ERROR_INSUFFICIENT_BUFFER || short_size!=size ||
        GetCurrentPackageId(&size,bytes)) ExitProcess(5);
    const PACKAGE_ID *id=(void *)bytes;
    if (id->processorArchitecture!=PROCESSOR_ARCHITECTURE_INTEL || id->version.Version!=0x0001000200030004ULL ||
        !equal(id->name,L"Fixture.Package") || !equal(id->publisher,L"CN=Fixture Publisher") ||
        id->resourceId || !equal(id->publisherId,L"123456789abcd")) ExitProcess(6);
    size=0;
    if (GetCurrentPackageInfo(0,&size,NULL,&count)!=ERROR_INSUFFICIENT_BUFFER || count!=2 ||
        size<2*sizeof(PACKAGE_INFO) || size>4096 || GetCurrentPackageInfo(0,&size,bytes,&count)) ExitProcess(7);
    const PACKAGE_INFO *graph=(void *)bytes;
    if (count!=2 || !equal(graph[0].path,path) || !equal(graph[0].packageFullName,name) ||
        !equal(graph[0].packageFamilyName,family) || !equal(graph[0].packageId.name,L"Fixture.Package") ||
        !equal(graph[1].packageId.name,L"Fixture.Framework") || !equal(graph[1].path,L"D:\\Fixture Framework"))
        ExitProcess(8);
    WCHAR text[MAX_PATH];
    size=MAX_PATH;
    if (GetCurrentPackageFullName(&size,text) || !equal(text,name)) ExitProcess(9);
    size=MAX_PATH;
    if (GetCurrentPackageFamilyName(&size,text) || !equal(text,family)) ExitProcess(10);
    size=MAX_PATH;
    if (GetCurrentPackagePath(&size,text) || !equal(text,path)) ExitProcess(11);
    size=MAX_PATH;
    if (GetPackagePathByFullName(name,&size,text) || !equal(text,path)) ExitProcess(12);
    size=MAX_PATH;
    if (GetCurrentApplicationUserModelId(&size,text) ||
        !equal(text,L"Fixture.Package_123456789abcd!Main")) ExitProcess(13);
    size=count=0;
    if (GetPackagesByPackageFamily(family,&count,NULL,&size,NULL)!=ERROR_INSUFFICIENT_BUFFER ||
        count!=1 || size!=ARRAYSIZE(name)) ExitProcess(14);
    PWSTR full[2]={NULL,(PWSTR)1};
    text[0]=L'!';
    size--;
    if (GetPackagesByPackageFamily(family,&count,full,&size,text)!=ERROR_INSUFFICIENT_BUFFER ||
        full[0] || text[0]!=L'!' || size!=ARRAYSIZE(name) ||
        GetPackagesByPackageFamily(family,&count,full,&size,text) || count!=1 ||
        full[0]!=text || full[1]!=(PWSTR)1 || !equal(text,name)) ExitProcess(15);
    ExitProcess(42);
}
