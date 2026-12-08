#ifndef EXECUTE_TEST_SOFTWARE_TEXTURE_H
#define EXECUTE_TEST_SOFTWARE_TEXTURE_H

#include "resource-device.h"

/* Test-only, single-threaded software provider. No DXGI adapter, D3D11 device,
 * WARP feature level, or public DXGI entry point is registered. */
HRESULT create_software_texture_device(IDXGIDevice **out);
BOOL is_software_texture_device(const IDXGIDevice *device);
HRESULT get_software_resource_texture(IDXGISurface *surface, software_resource_texture **out);
HRESULT create_software_texture(IDXGIDevice *device, UINT width, UINT height, IDXGISurface **out);
HRESULT create_software_render_texture(IDXGIDevice *device, UINT width, UINT height, IDXGISurface **out);

typedef struct software_texture_view software_texture_view;
/* Fixture-only render-target view and clear. Does not expose D3D11 COM. */
HRESULT create_software_texture_view(IDXGIDevice *device, IDXGISurface *texture, DXGI_FORMAT format,
                                     software_texture_view **out);
HRESULT clear_software_texture_view(IDXGIDevice *device, software_texture_view *view, const FLOAT rgba[4]);
void release_software_texture_view(software_texture_view *view);
HRESULT upload_software_texture(IDXGISurface *surface, const RECT *rect, const void *pixels,
                                SIZE_T size, UINT pitch);
HRESULT snapshot_software_texture(IDXGISurface *surface, void *pixels, SIZE_T size, UINT pitch);

#endif
