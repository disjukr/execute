#include <windows.h>
#include <appmodel.h>

static BOOL equal(LPCWSTR left,LPCWSTR right)
{
    return left && right && CompareStringOrdinal(left,-1,right,-1,FALSE)==CSTR_EQUAL;
}

void start(void)
{
    HMODULE base=LoadLibraryW(L"kernelbase.dll");
    LONG (WINAPI *id)(UINT32 *,BYTE *)=(void *)GetProcAddress(base,"GetCurrentPackageId");
    LONG (WINAPI *info)(UINT32,UINT32 *,BYTE *,UINT32 *)=(void *)GetProcAddress(base,"GetCurrentPackageInfo");
    LONG (WINAPI *info2)(UINT32,UINT32,UINT32 *,BYTE *,UINT32 *)=(void *)GetProcAddress(base,"GetCurrentPackageInfo2");
    HRESULT (WINAPI *info3)(UINT32,UINT32,UINT32 *,void *,UINT32 *)=(void *)GetProcAddress(base,"GetCurrentPackageInfo3");
    UINT32 length=0,count=93;
    if (!id || !info || !info2 || !info3 || id(NULL,NULL)!=ERROR_INVALID_PARAMETER) ExitProcess(1);
    UINT32 generation=99, generation_length=0, generation_count=99;
    if (info3(0,16,&generation_length,NULL,&generation_count)!=HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) ||
        generation_length || generation_count) ExitProcess(14);
    generation_length=sizeof(generation);
    if (info3(0,16,&generation_length,&generation,NULL) || generation_length!=sizeof(generation) || generation)
        ExitProcess(15);
    LONG status=id(&length,NULL);
    if (status==APPMODEL_ERROR_NO_PACKAGE) {
        if (length || info(0,&length,NULL,&count)!=APPMODEL_ERROR_NO_PACKAGE ||
            info2(0,2,&length,NULL,&count)!=APPMODEL_ERROR_NO_PACKAGE ||
            info3(0,2,&length,NULL,&count)!=HRESULT_FROM_WIN32(APPMODEL_ERROR_NO_PACKAGE) || length || count!=93)
            ExitProcess(2);
        ExitProcess(42);
    }
    if (status!=ERROR_INSUFFICIENT_BUFFER || length<=sizeof(PACKAGE_ID) || length>1024) ExitProcess(3);
    BYTE *allocation=VirtualAlloc(NULL,8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!allocation) ExitProcess(4);
    BYTE *bytes=allocation+4092;
    if (id(&length,bytes)) ExitProcess(5);
    const PACKAGE_ID *identity=(void *)bytes;
    if (identity->reserved || identity->processorArchitecture!=PROCESSOR_ARCHITECTURE_AMD64 ||
        identity->version.Version!=0x0001000200030004ULL || identity->resourceId ||
        !equal(identity->name,L"Fixture.Package") || !equal(identity->publisher,L"CN=Fixture Publisher") ||
        !equal(identity->publisherId,L"123456789abcd")) ExitProcess(6);

    length=0;
    if (info(0,&length,NULL,&count)!=ERROR_INSUFFICIENT_BUFFER || count!=2 || length>4096) ExitProcess(7);
    const UINT32 needed=length;
    --length;
    bytes[0]=0xa5;
    if (info(0,&length,bytes,&count)!=ERROR_INSUFFICIENT_BUFFER || length!=needed ||
        count!=2 || bytes[0]!=0xa5 || info(0,&length,bytes,&count)) ExitProcess(8);
    const PACKAGE_INFO *graph=(void *)bytes;
    HRESULT (WINAPI *target)(const WCHAR *,ULONGLONG *)=(void *)GetProcAddress(base,"AppXGetOSMaxVersionTested");
    ULONGLONG version=0;
    if (!target || target(graph[0].packageFullName,&version) || version!=0x000a000066720001ULL ||
        target(graph[1].packageFullName,&version)!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
        version!=0x000a000066720001ULL || target(NULL,&version)!=E_INVALIDARG) ExitProcess(20);
    if (graph[0].reserved || graph[0].flags!=PACKAGE_FILTER_HEAD ||
        !equal(graph[0].path,L"C:\\Apps\\Fixture") ||
        !equal(graph[0].packageFullName,L"Fixture.Package_1.2.3.4_x64__123456789abcd") ||
        !equal(graph[0].packageFamilyName,L"Fixture.Package_123456789abcd") ||
        graph[1].flags!=(PACKAGE_FILTER_DIRECT|PACKAGE_PROPERTY_FRAMEWORK) ||
        !equal(graph[1].packageId.name,L"Fixture.Framework")) ExitProcess(9);

    LONG (WINAPI *path2)(PCWSTR,UINT32,UINT32 *,WCHAR *)=(void *)GetProcAddress(base,"GetPackagePathByFullName2");
    HRESULT (WINAPI *redirect)(PCWSTR,BOOL *)=(void *)GetProcAddress(base,"IsMrtResourceRedirectionEnabled");
    WCHAR path[MAX_PATH];
    BOOL enabled=TRUE;
    length=0;
    if (!path2 || !redirect || path2(graph[0].packageFullName,0,&length,NULL)!=ERROR_INSUFFICIENT_BUFFER ||
        length>MAX_PATH || path2(graph[0].packageFullName,2,&length,path) || !equal(path,graph[0].path) ||
        path2(graph[0].packageFullName,1,&length,path)!=15707 ||
        path2(graph[0].packageFullName,5,&length,path)!=ERROR_NOT_FOUND ||
        path2(graph[0].packageFullName,6,&length,path)!=ERROR_INVALID_PARAMETER ||
        redirect(graph[0].packageFullName,&enabled) || enabled) ExitProcess(13);

    length=0;
    if (info2(0,2,&length,NULL,&count)!=ERROR_INSUFFICIENT_BUFFER || length!=needed || count!=2 ||
        info2(0,2,&length,bytes,&count) || !equal(graph[0].path,L"C:\\Apps\\Fixture") ||
        !equal(graph[1].path,L"D:\\Fixture Framework") ||
        info2(0,1,&length,bytes,&count)!=15707 || length!=needed ||
        info2(0,6,&length,bytes,&count)!=ERROR_INVALID_PARAMETER) ExitProcess(16);
    for (UINT32 type=3;type<=5;++type) {
        length=4096;
        if (info3(0,type,&length,bytes,&count) || count!=2 || length>=needed ||
            graph[0].path || graph[1].path ||
            !equal(graph[1].packageId.name,L"Fixture.Framework")) ExitProcess(17);
    }

    length=4096;
    if (info(PACKAGE_FILTER_RESOURCE,&length,bytes,&count) || count!=1 ||
        graph[0].flags!=PACKAGE_PROPERTY_RESOURCE ||
        !equal(graph[0].packageId.resourceId,L"split.language-en") ||
        graph[0].packageId.processorArchitecture!=PROCESSOR_ARCHITECTURE_NEUTRAL) ExitProcess(10);
    length=0;
    if (info(PACKAGE_FILTER_BUNDLE,&length,NULL,&count) || count || length) ExitProcess(11);
    count=77;
    if (info(PACKAGE_FILTER_DYNAMIC,&length,NULL,&count) || count!=77 || length ||
        !VirtualFree(allocation,0,MEM_RELEASE)) ExitProcess(12);
    ExitProcess(42);
}
