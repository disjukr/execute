#include <windows.h>
#include <errno.h>

#define CHECK(expr,n) do { if (!(expr)) ExitProcess(n); } while (0)

void start(void)
{
    HMODULE crt=LoadLibraryW(L"ucrtbase.dll");
    double (CDECL *fm)(double,double,double)=(void *)GetProcAddress(crt,"fma");
    float (CDECL *fmf)(float,float,float)=(void *)GetProcAddress(crt,"fmaf");
    double (CDECL *lb)(double)=(void *)GetProcAddress(crt,"logb");
    float (CDECL *lbf)(float)=(void *)GetProcAddress(crt,"logbf");
    LONGLONG (CDECL *lr)(double)=(void *)GetProcAddress(crt,"llround");
    LONGLONG (CDECL *lrf)(float)=(void *)GetProcAddress(crt,"llroundf");
    int *(CDECL *error)(void)=(void *)GetProcAddress(crt,"_errno");
    CHECK(crt && fm && fmf && lb && lbf && lr && lrf && error,10);

    /* A separate multiply followed by add would lose the product's low bits. */
    CHECK(fm(1.0+0x1p-30,1.0-0x1p-30,-1.0)==-0x1p-60,11);
    CHECK(fmf(1.0f+0x1p-14f,1.0f-0x1p-14f,-1.0f)==-0x1p-28f,12);
    /* A double intermediate rounds both sides to the same halfway point. */
    CHECK(fmf(0x1.001p+0f,0x1.001p+0f,0x1p-70f)==0x1.002002p+0f,13);
    CHECK(fmf(0x1.001p+0f,0x1.001p+0f,-0x1p-70f)==0x1.002p+0f,14);
    const double big=0x1.fffffffffffffp+1023;
    CHECK(fm(big,2.0,-big)==big,15);
    CHECK(fm(0x1p-1022,0x1p-53,0x1p-1074)==0x1p-1073,16);
    CHECK(fmf(0x1p-120f,0x1p-120f,0x1p-149f)==0x1p-149f,17);
    union {double d; ULONGLONG bits;} zero={fm(-0.,2.,-0.)};
    CHECK(zero.bits==0x8000000000000000ull,18);
    *error()=0;
    double invalid=fm(0.0,__builtin_inf(),1.0);
    CHECK(invalid!=invalid && *error()==EDOM,19);

    CHECK(lb(-0.25)==-2 && lb(0x1p-1074)==-1074 && lb(big)==1023,20);
    CHECK(lbf(0x1p-149f)==-149 && lbf(-16.0f)==4,21);
    *error()=0;
    CHECK(lb(-0.0)==-__builtin_inf() && *error()==ERANGE,22);
    CHECK(lb(-__builtin_inf())==__builtin_inf(),23);
    CHECK(lr(-0.5)==-1 && lr(0.5)==1 && lr(4294967296.5)==4294967297ll,24);
    CHECK(lrf(-1.5f)==-2 && lrf(0x1p40f)==(1ll<<40),25);
    *error()=0;
    CHECK(lr(-0x1p63)==(-9223372036854775807ll-1) && !*error(),26);
    CHECK(lr(0x1p63)==0 && *error()==EDOM,27);
    *error()=0;
    CHECK(lrf(__builtin_nanf(""))==0 && *error()==EDOM,28);
    CHECK(GetProcAddress(crt,"fmal")==(FARPROC)fm && GetProcAddress(crt,"_o_fmaf")==(FARPROC)fmf &&
          GetProcAddress(crt,"_logb")==(FARPROC)lb && GetProcAddress(crt,"_o_llroundl")==(FARPROC)lr,29);
    ExitProcess(42);
}
