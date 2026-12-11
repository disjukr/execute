/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <roapi.h>

static void check_design_mode(HMODULE combase)
{
    static const WCHAR name[] = L"Windows.ApplicationModel.DesignMode";
    static const IID ids[] = {
        {0x2c3893cc,0xf81a,0x4e7a,{0xb8,0x57,0x76,0xa8,0x08,0x87,0xe1,0x85}},
        {0x80cf8137,0xb064,0x4858,{0xbe,0xc8,0x3e,0xba,0x22,0x35,0x75,0x35}},
    };
    static const IID unknown_id = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    HRESULT (WINAPI *make)(LPCWSTR,UINT32,HSTRING *) = (void *)required(combase,"WindowsCreateString");
    HRESULT (WINAPI *drop)(HSTRING) = (void *)required(combase,"WindowsDeleteString");
    HRESULT (WINAPI *get)(HSTRING,REFIID,void **) = (void *)required(combase,"RoGetActivationFactory");
    void (WINAPI *free_ids)(void *) = (void *)required(combase,"CoTaskMemFree");
    IInspectable *statics[2], *identity[2];
    HSTRING class_id;
    ULONG count;
    IID *interfaces;

    if (make(name,ARRAYSIZE(name)-1,&class_id) != S_OK) ExitProcess(474);
    for (unsigned int i = 0; i < ARRAYSIZE(ids); ++i)
    {
        BOOLEAN enabled = TRUE;
        if (get(class_id,&ids[i],(void **)&statics[i]) != S_OK || !statics[i]) ExitProcess(475);
        HRESULT (WINAPI *get_enabled)(IInspectable *,BOOLEAN *) =
            (void *)((const void *const *)statics[i]->lpVtbl)[6];
        if (get_enabled(statics[i],&enabled) != S_OK || enabled ||
            get_enabled(statics[i],NULL) != E_POINTER) ExitProcess(476);
        if (statics[i]->lpVtbl->QueryInterface(statics[i],&unknown_id,(void **)&identity[i]) != S_OK)
            ExitProcess(477);
    }
    if (identity[0] != identity[1] ||
        statics[0]->lpVtbl->GetIids(statics[0],&count,&interfaces) != S_OK || count != 2 ||
        !InlineIsEqualGUID(&ids[0],&interfaces[0]) || !InlineIsEqualGUID(&ids[1],&interfaces[1]))
        ExitProcess(478);
    free_ids(interfaces);
    for (unsigned int i = 0; i < ARRAYSIZE(ids); ++i)
    {
        identity[i]->lpVtbl->Release(identity[i]);
        statics[i]->lpVtbl->Release(statics[i]);
    }
    drop(class_id);
}
