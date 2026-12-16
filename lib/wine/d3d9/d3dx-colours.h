/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* D3DX9 24 through 31 interpolate in normalized single precision,
 * rounding to eight bits only once. These versions use the three-colour
 * table for ordered endpoints even on surfaces with separate alpha. */
static unsigned d3dx_channel(float value)
{
    return (unsigned)(value * 255.0f + 0.5f);
}

static void build_dxtn_colour_table(WORD a, WORD b, DWORD table[4], enum wined3d_format_id format)
{
    table[0] = table[1] = table[2] = table[3] = 0;
    for (unsigned i = 0; i < 3; ++i) {
        unsigned shift = i == 2 ? 11 : i * 5, mask = i == 1 ? 63 : 31;
        float scale = i == 1 ? 1.0f/63 : 1.0f/31;
        float x = ((a >> shift) & mask) * scale, y = ((b >> shift) & mask) * scale;
        table[0] |= d3dx_channel(x) << (i * 8);
        table[1] |= d3dx_channel(y) << (i * 8);
        table[2] |= d3dx_channel(x + (y - x) * (a <= b ? 0.5f : 1.0f/3)) << (i * 8);
        if (a > b) table[3] |= d3dx_channel(y + (x - y) * (1.0f/3)) << (i * 8);
    }
}
