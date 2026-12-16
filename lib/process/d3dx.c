/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The guest bridge supplies a full, tightly packed D3D9 surface. Keep
 * the decoder's working memory private. Guest pages need not be adjacent
 * on the host and every write must follow the regular memory path. */
#include "memory.h"
#include "wine-d3dx.inc"

struct surface_load {
    uint32_t src, dst, width, height, bc, xrgb;
};

__attribute__((export_name("loadDxtSurface")))
int load_dxt_surface(uintptr_t request)
{
    struct surface_load load;
    if (!guest_can_access(request, sizeof(load), READ)) return 0;
    guest_read(&load, request, sizeof(load));
    const unsigned w = load.width, h = load.height;
    if (!w || w > 4096 || !h || h > 4096 || load.bc < 1 || load.bc > 3 || load.xrgb > 1)
        return 0;
    const uintptr_t src = load.src, dst = load.dst;
    const unsigned block = load.bc == 1 ? 8 : 16, pitch = ((w + 3) / 4) * block;
    const unsigned input = pitch * ((h + 3) / 4), output = 4 * w * h;
    if (!src || !dst || src + input > UINT32_MAX + 1ull || dst + output > UINT32_MAX + 1ull ||
        (src < dst + output && dst < src + input) ||
        !guest_can_access(src, input, READ) || !guest_can_access(dst, output, WRITE))
        return 0;

    /* Decode one strip at a time, without allocating a frame-sized
     * scratch buffer or passing a guest pointer to Wine. */
    enum { strip = 256 };
    UINT64 encoded[strip / 2];
    DWORD pixels[strip * 4];
    for (unsigned y = 0; y < h; y += 4) {
        for (unsigned x = 0; x < w; x += strip) {
            unsigned width = min(w - x, strip), rows = min(h - y, 4);
            unsigned bytes = ((width + 3) / 4) * block;
            guest_read(encoded, src + (y / 4) * pitch + (x / 4) * block, bytes);
            decompress_dxtn((BYTE *)encoded, (BYTE *)pixels, bytes, bytes, width * 4, width * 16,
                    width, rows, 1, load.bc);
            if (load.xrgb) {
                for (unsigned i = 0; i < width * rows; i++) pixels[i] &= 0x00ffffff;
            }
            for (unsigned i = 0; i < rows; i++)
                guest_write(dst + 4 * ((y + i) * w + x), pixels + i * width, width * 4);
        }
    }
    return 1;
}
