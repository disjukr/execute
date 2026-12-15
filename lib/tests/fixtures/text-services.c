/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <msctf.h>

static const CLSID category_class={0xa4b544a1,0x438d,0x4b41,{0x93,0x25,0x86,0x95,0x23,0xe2,0xd6,0xc7}};
static const CLSID display_class={0x3ce74de4,0x53d3,0x4d74,{0x8b,0x83,0x43,0x1b,0x38,0x28,0xba,0x53}};

#define check(test) do { if (!(test)) ExitProcess(__LINE__); } while (0)
static void create(REFCLSID cls,REFIID iid,void **out)
{
    IClassFactory *factory;
    check(DllGetClassObject(cls,&IID_IClassFactory,(void **)&factory)==S_OK);
    check(IClassFactory_CreateInstance(factory,NULL,iid,out)==S_OK);
    IClassFactory_Release(factory);
    check(DllCanUnloadNow()==S_FALSE);
}

void start(void)
{
    ITfCategoryMgr *first,*second;
    ITfDisplayAttributeMgr *display;
    TfGuidAtom a,b,c;
    GUID guid;
    BOOL equal;

    check(DllCanUnloadNow()==S_OK);
    create(&category_class,&IID_ITfCategoryMgr,(void **)&first);
    create(&category_class,&IID_ITfCategoryMgr,(void **)&second);
    create(&display_class,&IID_ITfDisplayAttributeMgr,(void **)&display);
    check(ITfCategoryMgr_RegisterGUID(first,&category_class,&a)==S_OK && a);
    ITfCategoryMgr_Release(first);
    check(ITfCategoryMgr_RegisterGUID(second,&category_class,&b)==S_OK && a==b);
    check(ITfCategoryMgr_RegisterGUID(second,&display_class,&c)==S_OK && a!=c);
    check(ITfCategoryMgr_GetGUID(second,a,&guid)==S_OK && guid.Data1==category_class.Data1);
    check(ITfCategoryMgr_IsEqualTfGuidAtom(second,c,&category_class,&equal)==S_OK && !equal);
    check(ITfCategoryMgr_IsEqualTfGuidAtom(second,c,&display_class,&equal)==S_OK && equal);
    ITfCategoryMgr_Release(second);
    check(DllCanUnloadNow()==S_FALSE);
    ITfDisplayAttributeMgr_Release(display);
    check(DllCanUnloadNow()==S_OK);
    ExitProcess(42);
}
