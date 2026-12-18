/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Included in Wine's create_storagefile after its flag checks. */
if (!pwcsName && (grfMode&STGM_DELETEONRELEASE)) {
    ILockBytes *bytes;
    *ppstgOpen=NULL;
    hr=CreateILockBytesOnHGlobal(NULL,TRUE,&bytes);
    if (FAILED(hr)) return hr;
    hr=Storage_Construct(NULL,NULL,bytes,grfMode,FALSE,TRUE,
                         pStgOptions->ulSectorSize,&newStorage);
    ILockBytes_Release(bytes);
    if (FAILED(hr)) return hr;
    hr=IStorage_QueryInterface(&newStorage->IStorage_iface,riid,ppstgOpen);
    IStorage_Release(&newStorage->IStorage_iface);
    return hr;
}
