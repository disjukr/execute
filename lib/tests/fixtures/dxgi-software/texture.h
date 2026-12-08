#ifndef EXECUTE_TEST_SOFTWARE_TEXTURE_H
#define EXECUTE_TEST_SOFTWARE_TEXTURE_H

#include <dxgi.h>

/* Test-only, single-threaded software provider. No DXGI adapter, D3D11 device,
 * WARP feature level, or public DXGI entry point is registered. */
HRESULT create_software_texture_device(IDXGIDevice **out);
BOOL is_software_texture_device(const IDXGIDevice *device);
HRESULT create_software_texture(IDXGIDevice *device, UINT width, UINT height, IDXGISurface **out);
HRESULT upload_software_texture(IDXGISurface *surface, const RECT *rect, const void *pixels,
                                SIZE_T size, UINT pitch);
HRESULT snapshot_software_texture(IDXGISurface *surface, void *pixels, SIZE_T size, UINT pitch);

#endif
