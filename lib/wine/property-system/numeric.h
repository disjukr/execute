/* Wine propsys/propvar.c uses the CRT only for string-valued numbers.
 * Resolve it on demand so a standalone property list needs no CRT. */
static FARPROC propvar_crt(const char *name)
{
    HMODULE module=GetModuleHandleW(L"ucrtbase.dll");
    if (!module) module=LoadLibraryW(L"ucrtbase.dll");
    return module ? GetProcAddress(module,name) : NULL;
}

static LONGLONG propvar_strtoll(char *text,char **end,int base)
{
    LONGLONG (__cdecl *convert)(const char *,char **,int)=(void *)propvar_crt("strtoll");
    if (text && convert) return convert(text,end,base);
    *end=text;
    return 0;
}

static LONG propvar_wcstol(WCHAR *text,WCHAR **end,int base)
{
    LONG (__cdecl *convert)(const WCHAR *,WCHAR **,int)=(void *)propvar_crt("wcstol");
    if (text && convert) return convert(text,end,base);
    *end=text;
    return 0;
}

/* The only comparison targets here are the ASCII Boolean spellings. */
static int propvar_compare(const void *left,const void *right,BOOL wide,BOOL fold)
{
    if (!left) return -1;
    for (SIZE_T i=0;;i++) {
        unsigned a=wide ? ((const WCHAR *)left)[i] : ((const BYTE *)left)[i];
        unsigned b=wide ? ((const WCHAR *)right)[i] : ((const BYTE *)right)[i];
        if (fold && a>='A' && a<='Z') a+='a'-'A';
        if (fold && b>='A' && b<='Z') b+='a'-'A';
        if (a!=b || !a) return (int)a-(int)b;
    }
}
#define propvar_compareA(a,b) propvar_compare(a,b,FALSE,FALSE)
#define propvar_compareW(a,b) propvar_compare(a,b,TRUE,FALSE)
#define propvar_compareiA(a,b) propvar_compare(a,b,FALSE,TRUE)
#define propvar_compareiW(a,b) propvar_compare(a,b,TRUE,TRUE)
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-propvar.inc"
#undef TRACE
#undef FIXME
