/* WinRT ABI adapters for Wine iertutil's Windows.Foundation.Uri. */
#define COBJMACROS
#define CONST_VTABLE
#include <initguid.h>
#include <windows.h>
#include <urlmon.h>
#include <winstring.h>
#include <activation.h>

typedef struct IUriRuntimeClass Uri;
typedef struct IWwwFormUrlDecoderRuntimeClass IWwwFormUrlDecoderRuntimeClass;
typedef IWwwFormUrlDecoderRuntimeClass WwwFormUrlDecoder;

static BOOL is_uri_class(HSTRING classid)
{
    static const WCHAR name[]=L"Windows.Foundation.Uri";
    UINT32 length;
    const WCHAR *text=WindowsGetStringRawBuffer(classid,&length);
    if (length!=ARRAYSIZE(name)-1) return FALSE;
    for (UINT32 i=0;i<length;i++) if (text[i]!=name[i]) return FALSE;
    return TRUE;
}

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-urlmon-runtime.inc"
