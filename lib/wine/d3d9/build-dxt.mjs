// SPDX-License-Identifier: LGPL-2.1-or-later
// The same wined3d decompressor handles BC1, BC2 and BC3. Build it for
// browsers without S3TC and for mip sizes WebGL cannot sample compressed.
import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf,readText,runCommand} from "../../build-tools.js";

export function buildDxtDecoder(zig,wine,work,assets) {
  const source=readText(join(wine,"dlls/wined3d/utils.c"));
  const rgb="(c[i].r << 16) | (c[i].g << 8) | c[i].b";
  const decoder=source.slice(indexOf(source,"static void rgb888_from_rgb565("),
    indexOf(source,"static void decompress_bc3("));
  indexOf(decoder,rgb);
  const types=`
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned int DWORD;
typedef unsigned long long UINT64;
typedef int BOOL;
#define FALSE 0
#define TRUE 1
#define min(a,b) ((a)<(b)?(a):(b))
enum wined3d_format_id { WINED3DFMT_BC1_UNORM=1, WINED3DFMT_BC2_UNORM, WINED3DFMT_BC3_UNORM };`;
  // The D3DX surface loader and WebGL share Wine's block and row
  // traversal. D3DX uses BGRA, a different palette and rounded alpha.
  const blocks=decoder.slice(indexOf(decoder,"static void build_bc3_alpha_table("));
  const alpha=[5,7].reduce((s,n)=>{
    const expression="(i + 1) * alpha1) / "+n;
    indexOf(s,expression);
    return s.replace(expression,"(i + 1) * alpha1 + "+(n>>1)+") / "+n);
  },blocks).replace("(alpha << 24)","((DWORD)alpha << 24)");
  writeFileSync(join(work,"wine-d3dx.inc"),types+"\n"+
    readText(join(import.meta.dirname,"d3dx-colours.h"))+"\n"+alpha);
  writeFileSync(join(work,"wine-dxt.c"),`${types}

/* WebGL wants RGBA bytes instead of D3D9's BGRA. */
${decoder.replace(rgb,"(c[i].b << 16) | (c[i].g << 8) | c[i].r").replace("(alpha << 24)","((DWORD)alpha << 24)")}

void decode(const BYTE *src,BYTE *dst,unsigned width,unsigned height,unsigned bc)
{
    UINT64 pitch=((width+3)/4)*(bc==1?8:16);
    decompress_dxtn(src,dst,pitch,pitch*((height+3)/4),width*4,width*height*4,width,height,1,bc);
}
`);
  runCommand([zig,"cc","-target","wasm32-freestanding","-O3","-ffreestanding","-nostdlib",
    "-Wl,--no-entry","-Wl,--export=decode","-Wl,--export=__heap_base","-Wl,--export-memory",
    "wine-dxt.c","-o",join(assets,"d3d9-dxt.wasm")],work);
}
