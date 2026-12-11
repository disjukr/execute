#include <windows.h>
#define PATHCCH_NO_DEPRECATE
#include <pathcch.h>

/* These legacy APIs are defined in Wine KernelBase, not PathCch.h. */
__declspec(dllimport) WCHAR *WINAPI PathFindExtensionW(LPCWSTR);
__declspec(dllimport) WCHAR *WINAPI PathFindFileNameW(LPCWSTR);
__declspec(dllimport) WCHAR *WINAPI PathFindNextComponentW(LPCWSTR);
__declspec(dllimport) int WINAPI PathGetDriveNumberW(LPCWSTR);
__declspec(dllimport) BOOL WINAPI PathIsFileSpecW(LPCWSTR);
__declspec(dllimport) BOOL WINAPI PathIsRelativeW(LPCWSTR);
__declspec(dllimport) BOOL WINAPI PathIsUNCW(LPCWSTR);
__declspec(dllimport) BOOL WINAPI PathIsUNCServerW(LPCWSTR);

#define CHECK(expr, code) do { if (!(expr)) ExitProcess(code); } while (0)
#define INSUFFICIENT_BUFFER HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)
#define NAME_TOO_LONG HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE)

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#include "wine-pathcch-tests.inc"

static BOOL eq(const WCHAR *a,const WCHAR *b)
{
    if (!a || !b) return a==b;
    while (*a==*b && *a) { ++a; ++b; }
    return *a==*b;
}

static SIZE_T copy_ascii(WCHAR *dst,const char *src)
{
    SIZE_T i=0;
    do { dst[i]=(unsigned char)src[i]; } while (src[i++]);
    return i;
}

static void test_append_and_remove_backslash(void)
{
    WCHAR out[160], suffix[160], expected[160];
    for (unsigned i=0;i<ARRAY_SIZE(append_tests);++i) {
        const struct append_test *t=&append_tests[i];
        copy_ascii(out,t->path1);
        copy_ascii(suffix,t->path2);
        copy_ascii(expected,t->result);
        CHECK(PathCchAppend(out,ARRAY_SIZE(out),suffix)==S_OK && eq(out,expected),226);
        copy_ascii(out,t->path1);
        CHECK(PathCchAppendEx(out,ARRAY_SIZE(out),suffix,0)==S_OK && eq(out,expected),227);
    }
    copy_ascii(out,"C:\\abc");
    CHECK(PathCchAppend(NULL,ARRAY_SIZE(out),suffix)==E_INVALIDARG &&
          PathCchAppendEx(out,0,L"next",0)==E_INVALIDARG &&
          PathCchAppend(out,PATHCCH_MAX_CCH+1,L"next")==E_INVALIDARG &&
          PathCchAppend(out,7,L"next")==INSUFFICIENT_BUFFER && eq(out,L"C:\\abc"),28);
    out[30]='!';
    CHECK(PathCchAppend(out,ARRAY_SIZE(out),NULL)==S_OK && eq(out,L"C:\\abc") &&
          out[30]=='!',29);
    CHECK(PathCchAppendEx(out,ARRAY_SIZE(out),L"file.",PATHCCH_DO_NOT_NORMALIZE_SEGMENTS)==S_OK &&
          eq(out,L"C:\\abc\\file.") && out[30]=='!',30);
    for (unsigned i=0;i<ARRAY_SIZE(removebackslashex_tests);++i) {
        const struct removebackslashex_test *t=&removebackslashex_tests[i];
        SIZE_T size=copy_ascii(out,t->path_in);
        copy_ascii(expected,t->path_out);
        CHECK(PathCchRemoveBackslash(out,size)==t->hr && eq(out,expected),31);
    }
    WCHAR no_nul[4]={'d','i','r','\\'};
    CHECK(PathCchRemoveBackslash(no_nul,ARRAY_SIZE(no_nul))==E_INVALIDARG &&
          no_nul[3]=='\\' && PathCchRemoveBackslash(out,0)==E_INVALIDARG &&
          PathCchRemoveBackslash(NULL,ARRAY_SIZE(out))==E_INVALIDARG,32);
    copy_ascii(out,"C:\\tmp\\");
    CHECK(PathCchRemoveBackslash(out,PATHCCH_MAX_CCH+1)==S_OK && eq(out,L"C:\\tmp") &&
          PathCchRemoveBackslash(out,ARRAY_SIZE(out))==S_FALSE,33);
}

static void test_extensions(void)
{
    WCHAR out[160], suffix[160], expected[160];
    for (unsigned i=0;i<ARRAY_SIZE(addextension_tests);++i) {
        const struct addextension_test *t=&addextension_tests[i];
        copy_ascii(out,t->path);
        copy_ascii(suffix,t->extension);
        copy_ascii(expected,t->expected ? t->expected : t->path);
        CHECK(PathCchAddExtension(out,ARRAY_SIZE(out),suffix)==t->hr && eq(out,expected),300+i);
    }
    for (unsigned i=0;i<ARRAY_SIZE(removeextension_tests);++i) {
        const struct removeextension_test *t=&removeextension_tests[i];
        copy_ascii(out,t->path);
        copy_ascii(expected,t->expected);
        CHECK(PathCchRemoveExtension(out,ARRAY_SIZE(out))==t->hr && eq(out,expected),350+i);
    }
    SIZE_T base=copy_ascii(out,"C:\\note");
    CHECK(PathCchAddExtension(NULL,160,L".txt")==E_INVALIDARG &&
          PathCchAddExtension(out,0,L".txt")==E_INVALIDARG &&
          PathCchAddExtension(out,base,NULL)==E_INVALIDARG &&
          PathCchAddExtension(out,PATHCCH_MAX_CCH+1,L".txt")==E_INVALIDARG &&
          PathCchAddExtension(out,base+3,L".txt")==INSUFFICIENT_BUFFER &&
          eq(out,L"C:\\note"),34);
    CHECK(PathCchAddExtension(out,base+4,L".txt")==S_OK && eq(out,L"C:\\note.txt") &&
          PathCchRemoveExtension(out,base+3)==E_INVALIDARG && eq(out,L"C:\\note.txt"),35);
    out[base+4]='!';
    CHECK(PathCchRemoveExtension(out,base+4)==S_OK &&
          eq(out,L"C:\\note") && !out[base] && !out[base+1] && !out[base+2] && out[base+4]=='!',36);
    CHECK(PathCchRemoveExtension(NULL,160)==E_INVALIDARG &&
          PathCchRemoveExtension(out,0)==E_INVALIDARG &&
          PathCchRemoveExtension(out,PATHCCH_MAX_CCH+1)==E_INVALIDARG,37);
    WCHAR no_nul[4]={'a','.','b','c'};
    const WCHAR *ext=NULL;
    const WCHAR nested[]=L"a.b\\메모.txt";
    CHECK(PathCchFindExtension(nested,ARRAY_SIZE(nested),&ext)==S_OK && ext==nested+6,143);
    CHECK(PathCchFindExtension(out,ARRAY_SIZE(out),&ext)==S_OK && ext==out+base-1,144);
    CHECK(PathCchFindExtension(no_nul,ARRAY_SIZE(no_nul),&ext)==E_INVALIDARG && !ext,145);
    CHECK(PathCchRemoveExtension(no_nul,ARRAY_SIZE(no_nul))==E_INVALIDARG &&
          PathCchAddExtension(no_nul,ARRAY_SIZE(no_nul),L"x")==E_INVALIDARG &&
          no_nul[1]=='.' && no_nul[3]=='c',38);
    WCHAR unicode[32]=L"폴더\\메모";
    CHECK(PathCchAddExtension(unicode,ARRAY_SIZE(unicode),L"문서")==S_OK &&
          eq(unicode,L"폴더\\메모.문서") &&
          PathCchRemoveExtension(unicode,ARRAY_SIZE(unicode))==S_OK &&
          eq(unicode,L"폴더\\메모"),39);
}

static void test_legacy_unc(void)
{
    static const struct {
        const WCHAR *path;
        BOOL unc;
        BOOL server;
    } cases[]={
        {NULL,FALSE,FALSE},
        {L"",FALSE,FALSE},
        {L"\\",FALSE,FALSE},
        {L"/",FALSE,FALSE},
        {L"//server",FALSE,FALSE},
        {L"C:\\folder",FALSE,FALSE},
        {L"server",FALSE,FALSE},
        {L"\\server",FALSE,FALSE},
        {L"\\\\",TRUE,TRUE},
        {L"\\\\server",TRUE,TRUE},
        {L"\\\\서버",TRUE,TRUE},
        {L"\\\\server/name",TRUE,TRUE},
        {L"\\\\server\\",TRUE,FALSE},
        {L"\\\\server\\share",TRUE,FALSE},
        {L"\\\\server\\share\\file",TRUE,FALSE},
        {L"\\\\?\\UNC\\server",TRUE,FALSE},
        {L"\\\\?\\UNC\\server\\share",TRUE,FALSE},
        {L"\\\\.\\pipe\\name",TRUE,FALSE},
        {L"\\\\?\\C:\\local",TRUE,FALSE},
    };
    for (unsigned i=0;i<ARRAY_SIZE(cases);++i) {
        CHECK(PathIsUNCW(cases[i].path)==cases[i].unc,400+i);
        CHECK(PathIsUNCServerW(cases[i].path)==cases[i].server,430+i);
    }
    /* The legacy tests are lexical; an extended disk path is not a
       network path under the separate PathCch helper's stricter grammar. */
    CHECK(!PathIsUNCEx(L"\\\\?\\C:\\local",NULL),40);
}

static void test_legacy_pointers(void)
{
    static const struct {
        const WCHAR *path;
        int filename, extension, next;
    } cases[]={
        {NULL,-1,-1,-1},
        {L"",0,0,-1},
        {L"file.txt",0,4,8},
        {L"C:\\foo.txt",3,6,3},
        {L"C:foo",2,5,5},
        {L"C:\\foo\\",3,7,3},
        {L"C:\\\\x",4,5,4},
        {L"\\\\srv\\share\\file",12,16,2},
        {L"a/b.c",2,3,5},
        {L"a.b/c",4,1,5},
        {L"a.b c",0,5,5},
        {L".gitignore",0,0,10},
        {L"dir.name\\file",9,13,9},
        {L"안녕\\문서.텍스트",3,5,3},
        {L"\U0001f4c1\\file.txt",3,7,3},
    };
    for (unsigned i=0;i<ARRAY_SIZE(cases);++i) {
        const WCHAR *path=cases[i].path;
        CHECK(PathFindFileNameW(path)==(cases[i].filename<0 ? NULL : path+cases[i].filename),500+i);
        CHECK(PathFindExtensionW(path)==(cases[i].extension<0 ? NULL : path+cases[i].extension),530+i);
        CHECK(PathFindNextComponentW(path)==(cases[i].next<0 ? NULL : path+cases[i].next),560+i);
    }
    WCHAR mutable_path[]=L"C:\\folder\\note.txt";
    WCHAR *filename=PathFindFileNameW(mutable_path);
    WCHAR *extension=PathFindExtensionW(mutable_path);
    CHECK(filename==mutable_path+10 && extension==mutable_path+14,590);
    *filename='N';
    *extension=0;
    CHECK(eq(mutable_path,L"C:\\folder\\Note") &&
          PathFindExtensionW(mutable_path)==extension,591);
}

static void test_legacy_path_classification(void)
{
    static const struct {
        const WCHAR *path;
        BOOL relative, file_spec;
        int drive;
    } cases[]={
        {NULL,TRUE,FALSE,-1},
        {L"",TRUE,TRUE,-1},
        {L".",TRUE,TRUE,-1},
        {L"..",TRUE,TRUE,-1},
        {L"\\",FALSE,FALSE,-1},
        {L"\\dir",FALSE,FALSE,-1},
        {L"/",TRUE,TRUE,-1},
        {L"dir/file",TRUE,TRUE,-1},
        {L"dir\\file",TRUE,FALSE,-1},
        {L":",TRUE,FALSE,-1},
        {L"ab:cd",TRUE,FALSE,-1},
        {L"C",TRUE,TRUE,-1},
        {L"A:",FALSE,FALSE,0},
        {L"c:file",FALSE,FALSE,2},
        {L"C:\\folder",FALSE,FALSE,2},
        {L"z:\\folder",FALSE,FALSE,25},
        {L"1:\\bad",FALSE,FALSE,-1},
        {L"한글",TRUE,TRUE,-1},
        {L"한:\\bad",FALSE,FALSE,-1},
        {L"\U0001f4c1:folder",TRUE,FALSE,-1},
        {L"\\\\server\\share",FALSE,FALSE,-1},
        {L"\\\\?\\",FALSE,FALSE,-1},
        {L"\\\\?\\Z:",FALSE,FALSE,25},
        {L"\\\\?\\c:\\local",FALSE,FALSE,2},
        {L"\\\\?\\UNC\\server\\share",FALSE,FALSE,-1},
        {L"\\\\.\\C:\\local",FALSE,FALSE,-1},
    };
    for (unsigned i=0;i<ARRAY_SIZE(cases);++i) {
        const WCHAR *path=cases[i].path;
        CHECK(PathIsRelativeW(path)==cases[i].relative,620+i);
        CHECK(PathIsFileSpecW(path)==cases[i].file_spec,650+i);
        CHECK(PathGetDriveNumberW(path)==cases[i].drive,680+i);
    }
}

void start(void)
{
    const DWORD last_error=0xe17e001u;
    WCHAR out[160], *owned=NULL, *end=NULL;
    SIZE_T remaining;
    static const WCHAR unc[]=L"\\\\?\\UNC\\Server\\Share\\file.dll";
    static const WCHAR guid_root[]=L"\\\\?\\Volume{e51a1864-6f2d-4019-b73d-f4e60e600c26}\\";
    const WCHAR *component=NULL;
    SetLastError(last_error);

    /* Expected paths follow the pinned Wine KernelBase path conformance tables. */
    CHECK(PathAllocCombine(L"C:\\a",L"..\\b",0,&owned)==S_OK && eq(owned,L"C:\\b"),1);
    CHECK(LocalFree(owned)==NULL,2);
    CHECK(PathAllocCombine(L"X:\\old",L"\\\\?\\C:",0,&owned)==S_OK && eq(owned,L"C:\\") &&
          LocalFree(owned)==NULL,3);
    CHECK(PathAllocCombine(L"\\\\server\\share\\old",L"\\new",0,&owned)==S_OK &&
          eq(owned,L"\\\\server\\share\\new") && LocalFree(owned)==NULL,4);
    CHECK(PathAllocCombine(NULL,NULL,0,&owned)==E_INVALIDARG && !owned,5);

    CHECK(PathAllocCanonicalize(L"C:\\Docs\\file.",PATHCCH_ENSURE_IS_EXTENDED_LENGTH_PATH,&owned)==S_OK &&
          eq(owned,L"\\\\?\\C:\\Docs\\file.") && LocalFree(owned)==NULL,6);
    CHECK(PathAllocCanonicalize(L"C:\\Docs",PATHCCH_ENSURE_TRAILING_SLASH,&owned)==S_OK &&
          eq(owned,L"C:\\Docs\\") && LocalFree(owned)==NULL,7);
    CHECK(PathAllocCanonicalize(L"C:",PATHCCH_FORCE_ENABLE_LONG_NAME_PROCESS,&owned)==E_INVALIDARG && !owned,8);
    CHECK(PathAllocCanonicalize(L"C:",PATHCCH_ALLOW_LONG_PATHS|PATHCCH_ENSURE_IS_EXTENDED_LENGTH_PATH,
          &owned)==E_INVALIDARG && !owned,9);
    CHECK(PathAllocCanonicalize(L"C:\\a\\....",PATHCCH_DO_NOT_NORMALIZE_SEGMENTS,&owned)==S_OK &&
          eq(owned,L"C:\\a\\....") && LocalFree(owned)==NULL,10);
    CHECK(PathCchCanonicalizeEx(out,160,L"C:\\a\\.\\b\\..\\file.",0)==S_OK &&
          eq(out,L"C:\\a\\file"),11);

    out[0]='!';
    CHECK(PathCchCanonicalizeEx(out,1,L"C:\\a",0)==INSUFFICIENT_BUFFER && out[0]=='!' &&
          PathCchCombineEx(out,1,L"C:",L"a",0)==INSUFFICIENT_BUFFER && !out[0],12);
    CHECK(PathCchCanonicalize(out,160,L"C:")==S_OK && eq(out,L"C:\\") &&
          PathCchCombine(out,160,L"C:",L"a")==S_OK && eq(out,L"C:\\a"),13);
    CHECK(PathCchAddBackslashEx(out,160,&end,&remaining)==S_OK &&
          eq(out,L"C:\\a\\") && end==out+5 && remaining==155 &&
          PathCchAddBackslash(out,160)==S_FALSE,14);
    WCHAR unterminated[2]={'a','b'};
    CHECK(PathCchAddBackslashEx(unterminated,2,&end,&remaining)==INSUFFICIENT_BUFFER &&
          !end && !remaining && unterminated[1]=='b' &&
          PathCchStripPrefix(unterminated,2)==E_INVALIDARG,15);

    CHECK(PathIsUNCEx(unc,&component) && eq(component,L"Server\\Share\\file.dll") &&
          PathCchSkipRoot(unc,&component)==S_OK && eq(component,L"file.dll"),16);
    CHECK(PathCchIsRoot(guid_root) && PathCchSkipRoot(guid_root,&component)==S_OK &&
          !*component && !PathIsUNCEx(guid_root,&component) && !component,17);
    CHECK(PathCchCombineEx(out,160,guid_root,L".\\a",0)==S_OK &&
          eq(out,L"\\\\?\\Volume{e51a1864-6f2d-4019-b73d-f4e60e600c26}\\a"),18);
    CHECK(PathCchStripToRoot(out,160)==S_OK && eq(out,guid_root),19);
    static const WCHAR device[]=L"\\\\.\\COM56";
    for (unsigned i=0;i<sizeof(device)/sizeof(device[0]);i++) out[i]=device[i];
    /* StripPrefix does not recognize the Win32 device prefix; lexical
       canonicalization separately treats its . as a path segment. */
    CHECK(PathCchStripPrefix(out,160)==S_FALSE && eq(out,device) &&
          PathCchCanonicalizeEx(out,160,device,0)==S_OK && eq(out,L"\\\\COM56"),20);
    CHECK(PathCchCombineEx(out,160,L"\\\\?\\uNc\\host\\share",L"x",0)==S_OK &&
          eq(out,L"\\\\host\\share\\x"),21);
    WCHAR long_path[300];
    long_path[0]='C'; long_path[1]=':'; long_path[2]='\\';
    for (int i=3;i<299;i++) long_path[i]='x';
    long_path[299]=0;
    CHECK(PathAllocCanonicalize(long_path,0,&owned)==NAME_TOO_LONG && !owned &&
          PathAllocCanonicalize(long_path,PATHCCH_ALLOW_LONG_PATHS,&owned)==S_OK &&
          owned[0]=='\\' && owned[1]=='\\' && owned[2]=='?' && owned[3]=='\\' &&
          eq(owned+4,long_path) && LocalFree(owned)==NULL,22);

    CHECK(PathCchRemoveFileSpec(NULL,160)==E_INVALIDARG &&
          PathCchRemoveFileSpec(out,0)==E_INVALIDARG,24);
    for (unsigned i=0;i<ARRAY_SIZE(removefilespec_tests);++i) {
        const struct removefilespec_test *test=&removefilespec_tests[i];
        WCHAR expected[160];
        unsigned j=0;
        do { out[j]=(unsigned char)test->path[j]; } while (test->path[j++]);
        CHECK(PathCchRemoveFileSpec(out,test->size ? test->size : 160)==test->hr,50+i);
        const char *wanted=test->expected ? test->expected : test->path;
        j=0;
        do { expected[j]=(unsigned char)wanted[j]; } while (wanted[j++]);
        CHECK(eq(out,expected),110+i);
        if (test->hr==S_OK && test->path[j-1] && test->path[j])
            CHECK(out[j]==(unsigned char)test->path[j],170+i);
    }
    WCHAR unicode_path[]=L"C:\\자료\\노트.txt";
    CHECK(PathCchRemoveFileSpec(unicode_path,sizeof(unicode_path)/sizeof(*unicode_path))==S_OK &&
          eq(unicode_path,L"C:\\자료"),25);
    test_append_and_remove_backslash();
    test_extensions();
    test_legacy_unc();
    test_legacy_pointers();
    test_legacy_path_classification();
    CHECK(GetLastError()==last_error,23);
    ExitProcess(42);
}
