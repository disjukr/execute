/* Media Foundation device sources. SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <mfidl.h>
#include <mferror.h>

/* No camera or microphone is exposed to the guest by the desktop. */
HRESULT WINAPI MFEnumDeviceSources(IMFAttributes *attrs,IMFActivate ***sources,UINT32 *count)
{
    if (!attrs || !sources || !count) return E_INVALIDARG;
    *sources=NULL;
    *count=0;
    GUID type;
    HRESULT hr=IMFAttributes_GetGUID(attrs,&MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,&type);
    if (FAILED(hr)) return hr;
    return IsEqualGUID(&type,&MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID) ||
        IsEqualGUID(&type,&MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_AUDCAP_GUID) ? S_OK : E_INVALIDARG;
}
HRESULT WINAPI MFCreateDeviceSource(IMFAttributes *attrs,IMFMediaSource **source)
{
    if (!attrs || !source) return E_INVALIDARG;
    *source=NULL;
    return MF_E_NOT_FOUND;
}
