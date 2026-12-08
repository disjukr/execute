#ifndef EXECUTE_TEST_SOFTWARE_RESOURCE_DEVICE_H
#define EXECUTE_TEST_SOFTWARE_RESOURCE_DEVICE_H

#include <d3d11.h>

/* Distinct fixture IIDs. Both objects control their DXGI interfaces' identity,
 * but neither advertises the public D3D11 interface. */
typedef struct software_resource_device software_resource_device;
typedef struct software_resource_texture software_resource_texture;
typedef struct software_resource_context software_resource_context;

EXTERN_C const IID IID_ExecuteSoftwareResourceDevice;
EXTERN_C const IID IID_ExecuteSoftwareResourceTexture;
EXTERN_C const IID IID_ExecuteSoftwareResourceContext;

struct software_resource_device {
    const struct software_resource_device_vtable {
        HRESULT (WINAPI *QueryInterface)(software_resource_device *, REFIID, void **);
        ULONG (WINAPI *AddRef)(software_resource_device *);
        ULONG (WINAPI *Release)(software_resource_device *);
        HRESULT (WINAPI *CreateTexture2D)(software_resource_device *, const D3D11_TEXTURE2D_DESC *,
                                          const D3D11_SUBRESOURCE_DATA *, SIZE_T, software_resource_texture **);
        HRESULT (WINAPI *ClearRenderTarget)(software_resource_device *, software_resource_texture *,
                                            const FLOAT rgba[4]);
        HRESULT (WINAPI *GetImmediateContext)(software_resource_device *, software_resource_context **);
    } *lpVtbl;
};

struct software_resource_texture {
    const struct software_resource_texture_vtable {
        HRESULT (WINAPI *QueryInterface)(software_resource_texture *, REFIID, void **);
        ULONG (WINAPI *AddRef)(software_resource_texture *);
        ULONG (WINAPI *Release)(software_resource_texture *);
        HRESULT (WINAPI *GetDevice)(software_resource_texture *, software_resource_device **);
        HRESULT (WINAPI *GetDesc)(software_resource_texture *, D3D11_TEXTURE2D_DESC *);
    } *lpVtbl;
};

/* Single-threaded immediate operations. Context has its own COM identity
 * but retains its owner while any context reference exists. */
struct software_resource_context {
    const struct software_resource_context_vtable {
        HRESULT (WINAPI *QueryInterface)(software_resource_context *, REFIID, void **);
        ULONG (WINAPI *AddRef)(software_resource_context *);
        ULONG (WINAPI *Release)(software_resource_context *);
        HRESULT (WINAPI *GetDevice)(software_resource_context *, software_resource_device **);
        HRESULT (WINAPI *UpdateSubresource)(software_resource_context *, software_resource_texture *,
                                            const RECT *, const D3D11_SUBRESOURCE_DATA *, SIZE_T);
        HRESULT (WINAPI *CopyTextureRegion)(software_resource_context *, software_resource_texture *, UINT, UINT,
                                            software_resource_texture *, const RECT *);
        HRESULT (WINAPI *Readback)(software_resource_context *, software_resource_texture *, void *, SIZE_T, UINT);
    } *lpVtbl;
};

#endif
