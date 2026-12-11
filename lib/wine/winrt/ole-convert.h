/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "wine/wingdi16.h"
#include "wine-ole32-convert.inc"

static HRESULT ensure_ole_stream(IStorage *storage)
{
    IStream *stream;
    HRESULT hr=IStorage_OpenStream(storage,L"\1Ole",NULL,STGM_READ|STGM_SHARE_EXCLUSIVE,0,&stream);
    if (SUCCEEDED(hr)) {
        IStream_Release(stream);
        return S_OK;
    }
    return hr==STG_E_FILENOTFOUND ? STORAGE_CreateOleStream(storage,0) : hr;
}

static HRESULT convert_embedded_storage(IStorage *destination,const OLECONVERT_OLESTREAM_DATA *data,
                                        const OLECONVERT_OLESTREAM_DATA *presentation)
{
    ULARGE_INTEGER offset={{0,0}};
    ILockBytes *bytes;
    HRESULT hr=CreateILockBytesOnHGlobal(NULL,TRUE,&bytes);
    if (FAILED(hr)) return hr;
    ULONG written=0;
    hr=ILockBytes_WriteAt(bytes,offset,data->pData,data->dwDataLength,&written);
    if (SUCCEEDED(hr) && written!=data->dwDataLength) hr=STG_E_WRITEFAULT;
    StorageImpl *embedded=NULL;
    if (SUCCEEDED(hr)) hr=StorageImpl_Construct(0,0,bytes,STGM_READ|STGM_SHARE_EXCLUSIVE,
                                              FALSE,FALSE,512,&embedded);
    ILockBytes_Release(bytes);
    if (FAILED(hr)) return hr;

    IStorage *source=&embedded->base.IStorage_iface;
    IStream *component;
    hr=IStorage_OpenStream(source,L"\1CompObj",NULL,STGM_READ|STGM_SHARE_EXCLUSIVE,0,&component);
    if (SUCCEEDED(hr)) {
        IStream_Release(component);
        hr=IStorage_CopyTo(source,0,NULL,NULL,destination);
        if (SUCCEEDED(hr)) hr=OLECONVERT_CreateOlePresStream(destination,presentation->dwMetaFileWidth,
            presentation->dwMetaFileHeight,presentation->pData,presentation->dwDataLength);
        if (SUCCEEDED(hr)) hr=ensure_ole_stream(destination);
    } else if (hr==STG_E_FILENOTFOUND) hr=E_NOTIMPL;
    IStorage_Release(source);
    return hr;
}

HRESULT WINAPI OleConvertOLESTREAMToIStorage(LPOLESTREAM input,LPSTORAGE destination,
                                           const DVTARGETDEVICE *device)
{
    if (!input || !input->lpstbl || !input->lpstbl->Get || !destination) return E_INVALIDARG;
    if (device) return E_NOTIMPL;
    OLECONVERT_OLESTREAM_DATA data[2]={{0}};
    HRESULT hr=OLECONVERT_LoadOLE10(input,&data[0],TRUE);
    if (SUCCEEDED(hr)) hr=OLECONVERT_LoadOLE10(input,&data[1],FALSE);
    if (SUCCEEDED(hr)) {
        if (data[0].dwDataLength>=sizeof(STORAGE_magic) &&
            !memcmp(data[0].pData,STORAGE_magic,sizeof(STORAGE_magic)))
            hr=convert_embedded_storage(destination,&data[0],&data[1]);
        else hr=E_NOTIMPL;
    }
    for (UINT i=0;i<ARRAY_SIZE(data);++i) {
        HeapFree(GetProcessHeap(),0,data[i].pData);
        HeapFree(GetProcessHeap(),0,data[i].pstrOleObjFileName);
    }
    return hr;
}
