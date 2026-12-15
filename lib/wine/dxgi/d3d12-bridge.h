/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The preview factory can accept a command queue without making DXGI
 * depend on D3D12. Query the queue for its swap chain provider. */
static const GUID queue_provider_id={0x33593077,0xf741,0x423b,{0xb8,0x90,0x69,0x50,0x3b,0x72,0x4a,0xdf}};
struct queue_provider {
    const struct queue_provider_vtbl {
        HRESULT (WINAPI *QueryInterface)(struct queue_provider *,REFIID,void **);
        ULONG (WINAPI *AddRef)(struct queue_provider *);
        ULONG (WINAPI *Release)(struct queue_provider *);
        HRESULT (WINAPI *CreateSwapChain)(struct queue_provider *,IDXGIFactory4 *,HWND,
            const DXGI_SWAP_CHAIN_DESC1 *,IDXGISwapChain1 **);
    } *lpVtbl;
};
