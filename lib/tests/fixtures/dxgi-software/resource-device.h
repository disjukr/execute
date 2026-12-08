#ifndef EXECUTE_TEST_SOFTWARE_RESOURCE_DEVICE_H
#define EXECUTE_TEST_SOFTWARE_RESOURCE_DEVICE_H

#include <d3d11.h>

/* Distinct fixture IIDs. Both objects control their DXGI interfaces' identity,
 * but neither advertises the public D3D11 interface. */
typedef struct software_resource_device software_resource_device;
typedef struct software_resource_texture software_resource_texture;

EXTERN_C const IID IID_ExecuteSoftwareResourceDevice;
EXTERN_C const IID IID_ExecuteSoftwareResourceTexture;

struct software_resource_device {
    const struct software_resource_device_vtable {
        HRESULT (WINAPI *QueryInterface)(software_resource_device *, REFIID, void **);
        ULONG (WINAPI *AddRef)(software_resource_device *);
        ULONG (WINAPI *Release)(software_resource_device *);
        HRESULT (WINAPI *CreateTexture2D)(software_resource_device *, const D3D11_TEXTURE2D_DESC *,
                                          const D3D11_SUBRESOURCE_DATA *, SIZE_T, software_resource_texture **);
        HRESULT (WINAPI *ClearRenderTarget)(software_resource_device *, software_resource_texture *,
                                            const FLOAT rgba[4]);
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

#endif
