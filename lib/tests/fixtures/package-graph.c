#include <windows.h>
#include <appmodel.h>

static BOOL equal(LPCWSTR left,LPCWSTR right)
{
    return left && right && CompareStringOrdinal(left,-1,right,-1,FALSE)==CSTR_EQUAL;
}

static void check_package_claims(BOOL packaged,PCWSTR expected)
{
    struct package_claim { ULONG flags,origin; } claim={0,0};
    LONG (WINAPI *query)(HANDLE,WCHAR *,SIZE_T *,WCHAR *,SIZE_T *,GUID *,struct package_claim *,ULONGLONG *)=
        (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlQueryPackageClaims");
    if (!query) ExitProcess(31);
    ULONG_PTR current_process_token=(ULONG_PTR)-4;
    LONG (WINAPI *information)(HANDLE,TOKEN_INFORMATION_CLASS,void *,ULONG,ULONG *)=
        (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQueryInformationToken");
    ULONG isolated=1,used=0;
    if (!information || information((HANDLE)current_process_token,TokenIsAppContainer,&isolated,sizeof(isolated),&used) ||
        isolated || used!=sizeof(isolated)) ExitProcess(68);
    WCHAR full[128],app[64];
    SIZE_T full_bytes=sizeof(full),app_bytes=sizeof(app);
    ULONGLONG attributes=99;
    GUID dynamic={1,2,3,{4}};
    BOOL (WINAPI *open_process)(HANDLE,DWORD,HANDLE *)=
        (void *)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),"OpenProcessToken");
    HANDLE token;
    if (!open_process || !open_process(GetCurrentProcess(),TOKEN_DUPLICATE,&token) ||
        query(token,NULL,NULL,NULL,NULL,NULL,NULL,NULL)!=(LONG)0xc0000022 || !CloseHandle(token))
        ExitProcess(32);
    struct { TOKEN_OWNER owner; SID sid; DWORD sub[4]; } owner;
    struct { TOKEN_MANDATORY_LABEL label; SID sid; } integrity;
    if (!open_process(GetCurrentProcess(),TOKEN_QUERY,&token) ||
        information(token,TokenOwner,&owner,sizeof(owner),&used) || used!=sizeof(TOKEN_OWNER)+28 ||
        owner.owner.Owner!=&owner.sid || owner.sid.SubAuthorityCount!=5 ||
        owner.sid.SubAuthority[0]!=SECURITY_NT_NON_UNIQUE || owner.sub[3]!=1000 ||
        information(token,TokenIntegrityLevel,NULL,0,&used)!=(LONG)0xc0000023 ||
        used!=sizeof(TOKEN_MANDATORY_LABEL)+sizeof(SID) ||
        information(token,TokenIntegrityLevel,&integrity,used,&used) ||
        integrity.label.Label.Sid!=&integrity.sid ||
        integrity.label.Label.Attributes!=(SE_GROUP_INTEGRITY|SE_GROUP_INTEGRITY_ENABLED) ||
        integrity.sid.Revision!=1 || integrity.sid.SubAuthorityCount!=1 ||
        integrity.sid.IdentifierAuthority.Value[5]!=16 ||
        integrity.sid.SubAuthority[0]!=SECURITY_MANDATORY_MEDIUM_RID ||
        query(token,NULL,NULL,NULL,NULL,NULL,NULL,NULL)!=(packaged ? 0 : (LONG)0xc0000225) ||
        !CloseHandle(token)) ExitProcess(32);
    if (query((HANDLE)3,NULL,NULL,NULL,NULL,NULL,NULL,&attributes)!=(LONG)0xc0000008 || attributes ||
        query((HANDLE)(LONG_PTR)-5,NULL,NULL,NULL,NULL,NULL,NULL,NULL)!=(LONG)0xc000007c)
        ExitProcess(32);
    LONG status=query((HANDLE)current_process_token,full,&full_bytes,app,&app_bytes,&dynamic,&claim,&attributes);
    if (!packaged) {
        if (status!=(LONG)0xc0000225 || attributes || full_bytes!=sizeof(full) || claim.flags ||
            dynamic.Data1!=1) ExitProcess(33);
        return;
    }
    const WCHAR *end=expected;
    while (*end) ++end;
    if (status || !equal(full,expected) || !equal(app,L"Main") ||
        full_bytes!=(SIZE_T)(end-expected+1)*sizeof(WCHAR) || app_bytes!=sizeof(L"Main") ||
        dynamic.Data1 || dynamic.Data2 || dynamic.Data3 || dynamic.Data4[0] ||
        attributes!=3 || claim.flags!=5 || claim.origin!=3) ExitProcess(34);
    full_bytes=sizeof(WCHAR);
    full[0]=L'?';
    if (query((HANDLE)current_process_token,full,&full_bytes,NULL,NULL,NULL,NULL,NULL)!=(LONG)0x80000005 ||
        full[0] || full_bytes!=sizeof(WCHAR) ||
        query((HANDLE)current_process_token,full,NULL,NULL,NULL,NULL,NULL,NULL)!=(LONG)0xc000000d)
        ExitProcess(35);
}

static void check_desktop_policy(HMODULE base)
{
    static const struct { const char *name; DWORD value; } rows[]={
        {"AppPolicyGetThreadInitializationType",0},
        {"AppPolicyGetProcessTerminationMethod",0},
        {"AppPolicyGetMediaFoundationCodecLoading",0},
        {"AppPolicyGetShowDeveloperDiagnostic",1},
        {"AppPolicyGetWindowingModel",2},
    };
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    for (unsigned i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        LONG (WINAPI *get)(HANDLE,DWORD *)=(void *)GetProcAddress(base,rows[i].name);
        if (!get || (void *)get!=(void *)GetProcAddress(kernel,rows[i].name)) ExitProcess(70);
        DWORD v=77;
        SetLastError(0x314);
        if (get((HANDLE)-4,&v) || v!=rows[i].value || GetLastError()!=0x314) ExitProcess(71);
        v=77;
        if (get(NULL,&v)!=ERROR_INVALID_PARAMETER || v!=77 ||
            get((HANDLE)-4,NULL)!=ERROR_INVALID_PARAMETER) ExitProcess(72);
        if (get((HANDLE)12345,&v)!=(LONG)0xc0000008 || v) ExitProcess(73);
    }
}

void start(void)
{
    HMODULE base=LoadLibraryW(L"kernelbase.dll");
    check_desktop_policy(base);
    LONG (WINAPI *id)(UINT32 *,BYTE *)=(void *)GetProcAddress(base,"GetCurrentPackageId");
    LONG (WINAPI *info)(UINT32,UINT32 *,BYTE *,UINT32 *)=(void *)GetProcAddress(base,"GetCurrentPackageInfo");
    LONG (WINAPI *info2)(UINT32,UINT32,UINT32 *,BYTE *,UINT32 *)=(void *)GetProcAddress(base,"GetCurrentPackageInfo2");
    HRESULT (WINAPI *info3)(UINT32,UINT32,UINT32 *,void *,UINT32 *)=(void *)GetProcAddress(base,"GetCurrentPackageInfo3");
    LONG (WINAPI *globalization)(UINT32,const void *,const void **)=(void *)GetProcAddress(base,"GetCurrentPackageGlobalizationContext");
    LONG (WINAPI *property)(const void *,UINT32,UINT32 *,void *)=(void *)GetProcAddress(base,"GetPackageGlobalizationProperty");
    LONG (WINAPI *open_settings)(ACCESS_MASK,void *,HKEY *)=(void *)GetProcAddress(base,"OpenGlobalizationUserSettingsKey");
    LONG (WINAPI *status_for_user)(HANDLE,PCWSTR,DWORD *)=(void *)GetProcAddress(base,"GetPackageStatusForUser");
    HRESULT (WINAPI *is_msix)(PCWSTR,BOOL *)=(void *)GetProcAddress(base,"CheckIsMSIXPackage");
    BOOL (WINAPI *open_token)(HANDLE,DWORD,HANDLE *)=(void *)GetProcAddress(base,"OpenProcessToken");
    LSTATUS (WINAPI *open_key)(HKEY,LPCWSTR,DWORD,REGSAM,HKEY *)=(void *)GetProcAddress(base,"RegOpenKeyExW");
    LSTATUS (WINAPI *close_key)(HKEY)=(void *)GetProcAddress(base,"RegCloseKey");
    LONG (WINAPI *nt_close)(HANDLE)=(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtClose");
    UINT32 length=0,count=93;
    if (!id || !info || !info2 || !info3 || !globalization || !property || !open_settings ||
        !open_key || !close_key || !nt_close || !status_for_user || !open_token ||
        id(NULL,NULL)!=ERROR_INVALID_PARAMETER) ExitProcess(1);
    PCWSTR head=L"Fixture.Package_1.2.3.4_x64__123456789abcd";
    PCWSTR unknown=L"Fixture.Unknown_1.2.3.4_x64__123456789abcd";
    BOOL format=7;
    if (!is_msix || is_msix(NULL,&format)!=HRESULT_FROM_WIN32(ERROR_MORE_DATA) || format!=7 ||
        is_msix(L"",&format)!=HRESULT_FROM_WIN32(ERROR_MORE_DATA) || format!=7 ||
        is_msix(unknown,NULL)!=E_INVALIDARG || is_msix(unknown,&format) || format)
        ExitProcess(25);
    DWORD flags=91;
    if (status_for_user(NULL,L"bad",&flags)!=ERROR_INVALID_PARAMETER || flags!=91 ||
        status_for_user(NULL,NULL,&flags)!=ERROR_INVALID_PARAMETER ||
        status_for_user(NULL,unknown,NULL)!=ERROR_INVALID_PARAMETER ||
        status_for_user((HANDLE)3,head,&flags)!=ERROR_INVALID_HANDLE || flags!=91 ||
        status_for_user(NULL,unknown,&flags) || flags) ExitProcess(22);
    HKEY settings, child;
    if (open_settings(KEY_READ,NULL,NULL)!=(LONG)0xc000000d ||
        open_settings(KEY_READ,NULL,&settings) || open_key(settings,L"Control Panel\\International",0,KEY_READ,&child) ||
        close_key(child) || nt_close(settings) ||
        open_key(settings,L"Control Panel\\International",0,KEY_READ,&child)!=ERROR_INVALID_HANDLE)
        ExitProcess(18);
    UINT32 generation=99, generation_length=0, generation_count=99;
    if (info3(0,16,&generation_length,NULL,&generation_count)!=HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) ||
        generation_length || generation_count) ExitProcess(14);
    generation_length=sizeof(generation);
    if (info3(0,16,&generation_length,&generation,NULL) || generation_length!=sizeof(generation) || generation)
        ExitProcess(15);
    LONG status=id(&length,NULL);
    check_package_claims(status!=APPMODEL_ERROR_NO_PACKAGE,head);
    LONG (WINAPI *by_family)(PCWSTR,UINT32 *,PWSTR *,UINT32 *,PWSTR)=
        (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetPackagesByPackageFamily");
    static const WCHAR family[]=L"fixture.package_123456789abcd";
    static const WCHAR resource_name[]=L"Fixture.Package_1.2.3.4_neutral_split.language-en_123456789abcd";
    UINT32 entries=0,units=0;
    if (!by_family || by_family(L"bad",&entries,NULL,&units,NULL)!=ERROR_INVALID_PARAMETER ||
        by_family(L"Absent.App_123456789abcd",&entries,NULL,&units,NULL) || entries || units) ExitProcess(71);
    LONG lookup=by_family(family,&entries,NULL,&units,NULL);
    if (status==APPMODEL_ERROR_NO_PACKAGE) {
        if (lookup || entries || units) ExitProcess(72);
    } else {
        WCHAR names[MAX_PATH];
        names[0]=L'!';
        WCHAR *full[2]={NULL,NULL};
        if (lookup!=ERROR_INSUFFICIENT_BUFFER || entries!=2 ||
            units!=lstrlenW(head)+1+ARRAYSIZE(resource_name) || units>MAX_PATH) ExitProcess(73);
        entries=1;
        if (by_family(family,&entries,full,&units,names)!=ERROR_INSUFFICIENT_BUFFER ||
            entries!=2 || full[0] || full[1] || names[0]!=L'!' ||
            by_family(family,&entries,full,&units,names) || full[0]!=names ||
            full[1]!=names+lstrlenW(head)+1 || !equal(full[0],head) || !equal(full[1],resource_name))
            ExitProcess(74);
    }
    for (unsigned app=0;app<2;++app) {
        LONG (WINAPI *name)(HANDLE,UINT32 *,WCHAR *)=(void *)GetProcAddress(base,
            app ? "GetApplicationUserModelId" : "GetPackageFamilyName");
        if (!app && (void *)name!=GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetPackageFamilyName"))
            ExitProcess(88);
        WCHAR result[128];
        UINT32 n=0;
        if (!name || name(NULL,&n,NULL)!=ERROR_INVALID_HANDLE ||
            name(GetCurrentProcess(),NULL,NULL)!=ERROR_INVALID_PARAMETER) ExitProcess(36);
        LONG code=name(GetCurrentProcess(),&n,NULL);
        if (status==APPMODEL_ERROR_NO_PACKAGE) {
            if (code!=(app ? APPMODEL_ERROR_NO_APPLICATION : APPMODEL_ERROR_NO_PACKAGE)) ExitProcess(37);
        } else if (code!=ERROR_INSUFFICIENT_BUFFER || !n || n>ARRAYSIZE(result) ||
            name(GetCurrentProcess(),&n,result) ||
            !equal(result,app ? L"Fixture.Package_123456789abcd!Main" : L"Fixture.Package_123456789abcd"))
            ExitProcess(38);
    }
    if (is_msix(L"fixture.package_1.2.3.4_X64__123456789abcd",&format) ||
        format!=(status!=APPMODEL_ERROR_NO_PACKAGE)) ExitProcess(26);
    if (is_msix(L"Fixture.Framework_1.0.0.0_x64__123456789abcd",&format) || format) ExitProcess(27);
    format=7;
    HRESULT resource_format=is_msix(L"Fixture.Package_1.2.3.4_neutral_split.language-en_123456789abcd",&format);
    if (status==APPMODEL_ERROR_NO_PACKAGE ? (resource_format || format) :
        (resource_format!=HRESULT_FROM_WIN32(ERROR_NOT_FOUND) || format!=7)) ExitProcess(28);
    const void *context=NULL;
    if (status==APPMODEL_ERROR_NO_PACKAGE) {
        if (length || info(0,&length,NULL,&count)!=APPMODEL_ERROR_NO_PACKAGE ||
            info2(0,2,&length,NULL,&count)!=APPMODEL_ERROR_NO_PACKAGE ||
            info3(0,2,&length,NULL,&count)!=HRESULT_FROM_WIN32(APPMODEL_ERROR_NO_PACKAGE) || length || count!=93)
            ExitProcess(2);
        if (globalization(0,NULL,&context)!=APPMODEL_ERROR_NO_PACKAGE || context) ExitProcess(19);
        if (status_for_user(NULL,head,&flags) || flags) ExitProcess(23);
        ExitProcess(42);
    }
    LONG (WINAPI *resources)(UINT32,const void *,const void **)=(void *)GetProcAddress(base,"GetCurrentPackageResourcesContext");
    LONG (WINAPI *app_resources)(UINT32,const void *,const void **)=(void *)GetProcAddress(base,"GetCurrentPackageApplicationResourcesContext");
    LONG (WINAPI *resource)(const void *,UINT32,UINT32 *,void *,UINT32 *)=(void *)GetProcAddress(base,"GetPackageResourcesProperty");
    const void *table=NULL,*app_table=NULL;
    UINT32 value=0,kind=0,size=0;
    if (!resources || !app_resources || !resource || resources(0,NULL,&table) ||
        app_resources(0,NULL,&app_table) || table==app_table ||
        resource(table,1,&size,NULL,&kind)!=ERROR_INSUFFICIENT_BUFFER || size!=4 || kind!=1 ||
        resource(table,1,&size,&value,NULL) || value!=0x04030201 ||
        resource(app_table,1,&size,&value,NULL)!=ERROR_NOT_FOUND ||
        resource(app_table,2,&size,&value,&kind) || value!=0x08070605 || kind) ExitProcess(27);
    UINT32 properties[2]={0,99}, prop_size=0;
    const void *again=NULL;
    if (globalization(1,NULL,&context)!=ERROR_NOT_FOUND || context ||
        globalization(0,NULL,&context) || !context || globalization(0,NULL,&again) || again!=context ||
        property(context,2,&prop_size,NULL)!=ERROR_INSUFFICIENT_BUFFER || prop_size!=4 ||
        property(context,2,&prop_size,properties) || properties[0]!=1 || properties[1]!=99)
        ExitProcess(20);
    prop_size=sizeof(properties);
    if (property(context,1,&prop_size,properties) || prop_size!=4 ||
        properties[0]!=2 || properties[1] || property(context,3,&prop_size,properties)!=ERROR_INVALID_PARAMETER)
        ExitProcess(21);
    HANDLE token;
    if (status_for_user(NULL,head,&flags) || flags!=0x400 ||
        status_for_user((HANDLE)(LONG_PTR)-4,L"fixture.framework_1.0.0.0_x64__123456789abcd",&flags) || flags!=1 ||
        !open_token(GetCurrentProcess(),TOKEN_QUERY,&token) ||
        status_for_user(token,head,&flags) || flags!=0x400 || nt_close(token) ||
        status_for_user(token,head,&flags)!=ERROR_INVALID_HANDLE || flags!=0x400) ExitProcess(24);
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
    LONG (WINAPI *find_family)(PCWSTR,UINT32,UINT32 *,PWSTR *,UINT32 *,PWSTR,UINT32 *)=
        (void *)GetProcAddress(base,"FindPackagesByPackageFamily");
    LONG (WINAPI *staged)(PCWSTR,UINT32 *,PWSTR)=(void *)GetProcAddress(base,"GetStagedPackagePathByFullName");
    UINT32 matches=0,chars=0,family_properties=0;
    WCHAR *found=NULL;
    if (!find_family || !staged ||
        find_family(graph[1].packageFamilyName,PACKAGE_FILTER_DIRECT,&matches,NULL,&chars,NULL,NULL)!=ERROR_INSUFFICIENT_BUFFER ||
        matches!=1 || !chars || chars>MAX_PATH) ExitProcess(28);
    path[0]='!';
    --chars;
    if (find_family(graph[1].packageFamilyName,PACKAGE_FILTER_DIRECT,&matches,&found,&chars,path,&family_properties)!=ERROR_INSUFFICIENT_BUFFER ||
        found || path[0]!='!' || find_family(graph[1].packageFamilyName,PACKAGE_FILTER_DIRECT,&matches,&found,&chars,path,&family_properties) ||
        found!=path || !equal(found,graph[1].packageFullName) || family_properties!=PACKAGE_PROPERTY_FRAMEWORK) ExitProcess(29);
    if (find_family(graph[1].packageFamilyName,PACKAGE_FILTER_HEAD,&matches,&found,&chars,path,NULL) ||
        matches || chars || staged(graph[0].packageFullName,&chars,NULL)!=ERROR_INSUFFICIENT_BUFFER ||
        chars>MAX_PATH || staged(graph[0].packageFullName,&chars,path) || !equal(path,graph[0].path)) ExitProcess(30);
    LONG (WINAPI *current_path2)(UINT32,UINT32 *,WCHAR *)=(void *)GetProcAddress(base,"GetCurrentPackagePath2");
    length=0;
    if (!current_path2 || current_path2(0,&length,NULL)!=ERROR_INSUFFICIENT_BUFFER ||
        length>MAX_PATH || current_path2(2,&length,path) || !equal(path,graph[0].path) ||
        current_path2(1,&length,path)!=15707 || current_path2(5,&length,path)!=ERROR_NOT_FOUND ||
        current_path2(6,&length,path)!=ERROR_INVALID_PARAMETER) ExitProcess(67);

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
