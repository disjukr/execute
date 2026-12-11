#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>

/* Exercise the actual guest NTDLL activation context, not a replacement COM
 * registry. The platform combase consumes these same redirection records. */
NTSYSAPI LONG NTAPI RtlCreateActivationContext(void **,const ACTCTXW *);
NTSYSAPI LONG NTAPI RtlActivateActivationContext(ULONG,void *,ULONG_PTR *);
NTSYSAPI void NTAPI RtlDeactivateActivationContext(ULONG,ULONG_PTR);
NTSYSAPI LONG NTAPI RtlGetActiveActivationContext(void **);
NTSYSAPI void NTAPI RtlReleaseActivationContext(void *);
NTSYSAPI LONG NTAPI RtlFindActivationContextSectionGuid(ULONG,const GUID *,ULONG,
                                                       const GUID *,void *);

static const CLSID open_class={0xdc1c5a9c,0xe88a,0x4dde,{0xa5,0xa1,0x60,0xf8,0x2a,0x20,0xae,0xf7}};
static const CLSID save_class={0xc0b4e2f3,0xba21,0x4773,{0x8d,0xba,0x33,0x5e,0xc9,0x46,0xeb,0x8b}};
static const CLSID unrelated={0x00000323,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID factory_iid={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID open_iid={0xd57c7288,0xd4ad,0x4768,{0xbe,0x02,0x9d,0x96,0x95,0x32,0xd9,0x60}};
static const IID save_iid={0x84bccd23,0x5fde,0x4cdb,{0xae,0xa4,0xaf,0x64,0xb8,0x3d,0x78,0xab}};
static const GUID local_appdata={0xf1b32785,0x6fba,0x4fcf,{0x9d,0x55,0x7b,0x8e,0x7f,0x15,0x70,0x91}};
static const WCHAR module_name[]=L"execute-guest-file-dialogs.dll";
static const LONG key_missing=(LONG)0xc0150008;

/* Layout consumed by Wine combase (combase.c:com_get_class_object). */
struct redirect_header {
    ULONG size, flags, model;
    GUID clsid, alias, original, tlbid;
    ULONG name_length, name_offset;
};

static BOOL equal_guid(const GUID *a,const GUID *b)
{
    const BYTE *x=(const BYTE *)a,*y=(const BYTE *)b;
    for (UINT i=0;i<sizeof(*a);i++) if (x[i]!=y[i]) return FALSE;
    return TRUE;
}
static LONG find_class(const CLSID *cls,ACTCTX_SECTION_KEYED_DATA *data)
{
    data->cbSize=sizeof(*data);
    return RtlFindActivationContextSectionGuid(FIND_ACTCTX_SECTION_KEY_RETURN_HACTCTX,NULL,
                                              ACTIVATION_CONTEXT_SECTION_COM_SERVER_REDIRECTION,
                                              cls,data);
}

static void assert_unregistered(void)
{
    ACTCTX_SECTION_KEYED_DATA data={0};
    if (find_class(&open_class,&data)!=key_missing ||
        find_class(&save_class,&data)!=key_missing) ExitProcess(1);
}

static CLSID check_class(void *context,const CLSID *cls,REFIID iid,REFIID wrong_iid)
{
    typedef HRESULT (WINAPI *get_factory)(REFCLSID,REFIID,void **);
    ACTCTX_SECTION_KEYED_DATA data={0};
    if (find_class(cls,&data) || data.hActCtx!=context || !data.lpSectionBase ||
        !data.lpData || data.ulLength<sizeof(struct redirect_header) ||
        data.ulAssemblyRosterIndex!=1) ExitProcess(2);
    const struct redirect_header *record=data.lpData;
    if (record->model!=1 || !equal_guid(&record->clsid,cls) ||
        record->name_length!=sizeof(module_name)-sizeof(WCHAR) ||
        record->name_offset>data.ulSectionTotalLength ||
        sizeof(module_name)>data.ulSectionTotalLength-record->name_offset) ExitProcess(3);
    const WCHAR *name=(const WCHAR *)((const BYTE *)data.lpSectionBase+record->name_offset);
    for (UINT i=0;i<sizeof(module_name)/sizeof(*module_name);++i)
        if (name[i]!=module_name[i]) ExitProcess(4);

    HMODULE dll=LoadLibraryW(name);
    if (!dll) ExitProcess(5);
    get_factory get=(get_factory)GetProcAddress(dll,"DllGetClassObject");
    IClassFactory *factory=NULL;
    if (!get || get(&record->clsid,&factory_iid,(void **)&factory)!=S_OK || !factory)
        ExitProcess(6);
    CLSID alias=record->alias;
    ACTCTX_SECTION_KEYED_DATA by_alias={0};
    if (find_class(&alias,&by_alias) || by_alias.hActCtx!=context || by_alias.lpData!=record)
        ExitProcess(23);
    RtlReleaseActivationContext(by_alias.hActCtx);
    RtlReleaseActivationContext(data.hActCtx);

    IFileDialog *one=NULL,*two=NULL;
    if (IClassFactory_CreateInstance(factory,NULL,wrong_iid,(void **)&one)!=E_NOINTERFACE || one ||
        IClassFactory_CreateInstance(factory,NULL,iid,(void **)&one)!=S_OK || !one ||
        IClassFactory_CreateInstance(factory,NULL,iid,(void **)&two)!=S_OK || !two ||
        one==two) ExitProcess(7);
    IClassFactory_Release(factory);
    IShellItem *item=NULL;
    if (IFileDialog_SetTitle(one,L"Scoped guest dialog")!=S_OK ||
        IFileDialog_GetResult(one,&item)!=E_UNEXPECTED || item) ExitProcess(8);
    IFileDialog_Release(one);
    IFileDialog_Release(two);
    /* Compact loader keeps mapped modules until process exit. Deactivating
     * the context revokes redirection, not extant module references. */
    return alias;
}

static void *check_baseline(void *expected)
{
    ACTCTX_SECTION_KEYED_DATA data={0};
    if (find_class(&unrelated,&data) || !data.hActCtx ||
        (expected && data.hActCtx!=expected)) ExitProcess(18);
    return data.hActCtx;
}

static void check_package_binding(void)
{
    static const WCHAR local[]=L"D:\\ApplicationData\\試験\\LocalState";
    LPWSTR path=NULL;
    if (SHGetKnownFolderPath(&local_appdata,0x00080000|KF_FLAG_DONT_VERIFY,NULL,&path)!=S_OK || !path)
        ExitProcess(20);
    for (UINT i=0;i<sizeof(local)/sizeof(*local);++i)
        if (path[i]!=local[i]) ExitProcess(21);
    if (!HeapFree(GetProcessHeap(),0,path)) ExitProcess(22);
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    LONG (WINAPI *current_path)(UINT32 *,PWSTR)=(void *)GetProcAddress(kernel,"GetCurrentPackagePath");
    LONG (WINAPI *name_path)(PCWSTR,UINT32 *,PWSTR)=(void *)GetProcAddress(kernel,"GetPackagePathByFullName");
    static const WCHAR own_root[]=L"C:\\GuestFixture";
    static const WCHAR dep_root[]=L"D:\\Frameworks\\Fixture Dependency";
    static const WCHAR dep_name[]=L"fixture.dependency_2.0.0.0_X64__76543210abcde";
    WCHAR buffer[MAX_PATH];
    UINT32 size=0;
    if (!current_path || !name_path || current_path(&size,NULL)!=ERROR_INSUFFICIENT_BUFFER ||
        size!=ARRAYSIZE(own_root) || current_path(&size,buffer) ||
        CompareStringOrdinal(buffer,-1,own_root,-1,FALSE)!=CSTR_EQUAL) ExitProcess(24);
    size=1;
    buffer[0]=L'!';
    if (name_path(dep_name,&size,buffer)!=ERROR_INSUFFICIENT_BUFFER || size!=ARRAYSIZE(dep_root) ||
        buffer[0]!=L'!' || name_path(dep_name,&size,buffer) ||
        CompareStringOrdinal(buffer,-1,dep_root,-1,FALSE)!=CSTR_EQUAL) ExitProcess(25);
    if (name_path(L"Missing.Dependency_2.0.0.0_x64__76543210abcde",&size,buffer)!=ERROR_NOT_FOUND ||
        name_path(L"..\\bad",&size,buffer)!=ERROR_INVALID_PARAMETER) ExitProcess(26);
}

static void assert_picker_alias_inactive(const CLSID *alias,void *baseline)
{
    ACTCTX_SECTION_KEYED_DATA data={0};
    LONG status=find_class(alias,&data);
    if (status==key_missing) return;
    /* Wine generates aliases from a tick-based seed. Separate contexts may
     * have colliding aliases; only the original context may answer now. */
    const struct redirect_header *record=data.lpData;
    if (status || data.hActCtx!=baseline || !record || data.ulLength<sizeof(*record) ||
        !equal_guid(&record->clsid,&unrelated)) ExitProcess(17);
    RtlReleaseActivationContext(data.hActCtx);
}

void start(void)
{
    assert_unregistered();
    void *baseline=check_baseline(NULL);
    HMODULE process_image=GetModuleHandleW(NULL);
    check_package_binding();
    if (GetModuleHandleW(module_name) || GetModuleHandleW(L"comdlg32.dll")) ExitProcess(10);
    const WCHAR *cmd=GetCommandLineW();
    while (*cmd) ++cmd;
    if (cmd[-1]==L'0') ExitProcess(42); /* no default registration or module load */

    ACTCTXW spec={.cbSize=sizeof(spec),.dwFlags=ACTCTX_FLAG_HMODULE_VALID|ACTCTX_FLAG_RESOURCE_NAME_VALID,
                  .lpResourceName=MAKEINTRESOURCEW(2),.hModule=process_image};
    void *context=NULL,*active=NULL;
    ULONG_PTR cookie=0;
    if (RtlCreateActivationContext(&context,&spec) || !context) ExitProcess(11);
    assert_unregistered(); /* creation alone doesn't change lookup */
    if (RtlActivateActivationContext(0,context,&cookie) || !cookie) ExitProcess(12);
    if (RtlGetActiveActivationContext(&active) || active!=context) ExitProcess(13);
    RtlReleaseActivationContext(active);
    RtlReleaseActivationContext(context); /* active stack holds its own reference */

    RtlReleaseActivationContext(check_baseline(baseline));
    check_package_binding();
    CLSID open_alias=check_class(context,&open_class,&open_iid,&save_iid);
    CLSID save_alias=check_class(context,&save_class,&save_iid,&open_iid);
    if (GetModuleHandleW(L"comdlg32.dll")) ExitProcess(15);

    RtlDeactivateActivationContext(0,cookie);
    if (RtlGetActiveActivationContext(&active) || active) ExitProcess(16);
    assert_unregistered();
    RtlReleaseActivationContext(check_baseline(baseline));
    assert_picker_alias_inactive(&open_alias,baseline);
    assert_picker_alias_inactive(&save_alias,baseline);
    RtlReleaseActivationContext(baseline);
    check_package_binding();
    if (GetModuleHandleW(NULL)!=process_image) ExitProcess(19);
    ExitProcess(42);
}
