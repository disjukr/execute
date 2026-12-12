/* SPDX-License-Identifier: LGPL-2.1-or-later */
static const IID completed_result_iid =
    {0x88c66009,0x12f7,0x58e2,{0x8d,0xbe,0x6e,0xfc,0x62,0x0c,0x85,0xba}};
static HRESULT completed_class_name(HSTRING *name)
{
    static const WCHAR class_name[]=
        L"Windows.Foundation.IAsyncOperation`1<Windows.Security.Credentials.WebAccountProvider>";
    return WindowsCreateString(class_name,ARRAYSIZE(class_name)-1,name);
}

#define completed_alloc string_alloc
#define completed_free string_free
#define completed_guid agile_same_guid
#define completed_unknown agile_unknown
#define completed_marker agile_marker
#define completed_inspectable region_inspectable_iid
#define completed_copy_iids dragdrop_copy_iids
#include "completed-operation.h"
#undef completed_copy_iids
#undef completed_inspectable
#undef completed_marker
#undef completed_unknown
#undef completed_guid
#undef completed_free
#undef completed_alloc

static HRESULT WINAPI web_account_trust(IInspectable *self,TrustLevel *trust)
{
    return completed_trust(self,trust);
}

static HRESULT web_account_async_create(IInspectable **out)
{
    return completed_async_create(S_OK,NULL,out);
}
