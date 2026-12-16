/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
static UINT surface_block_bytes(D3DFORMAT format)
{
    switch (format) {
        case D3DFMT_DXT1: return 8;
        case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5: return 16;
        default: return 0;
    }
}
static UINT texture_pixel_bytes(D3DFORMAT format)
{
    switch (format) {
        case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: return 4;
        case D3DFMT_A4R4G4B4: case D3DFMT_R5G6B5: case D3DFMT_A1R5G5B5: return 2;
        case D3DFMT_A8: case D3DFMT_L8: return 1;
        default: return 0;
    }
}
