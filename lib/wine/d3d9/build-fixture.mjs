// Build the AMD64 Direct3D 9 frontend from the SDK vtables.
import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf,outputOf,readText,runCommand} from "../../build-tools.js";
export function buildD3D9Fixture(zig,work,{runtime=false}={}) {
  const run=(...args)=>runCommand([zig,...args],work);
  const target=["-target","x86_64-windows-gnu"];
  writeFileSync(join(work,"d3d9-sdk.c"),"#include <d3d9.h>\n");
  const sdk=outputOf([zig,"cc",...target,"-E","-P","d3d9-sdk.c"],work);
  // Keep Wine's FVF conversion. The WebGL2 backend needs element sizes
  // and offsets but has its own storage formats.
  const decl=readText(join(import.meta.dirname,"../../../vendor/wine/dlls/d3d9/vertexdeclaration.c")).replaceAll("\r","");
  const types=decl.slice(indexOf(decl,"static const struct\n{"),indexOf(decl,"static inline struct d3d9_vertex_declaration"))
    .replace("    enum wined3d_format_id format;\n","").replaceAll(/\{WINED3DFMT_\w+,\s*/g,"{");
  const fvf=decl.slice(indexOf(decl,"HRESULT vdecl_convert_fvf("),indexOf(decl,"static HRESULT WINAPI d3d9_vertex_declaration_QueryInterface"))
    .replace("malloc(size * sizeof(*elements))","HeapAlloc(GetProcessHeap(),0,size * sizeof(*elements))");
  writeFileSync(join(work,"wine-d3d9-fvf.inc"),decl.slice(0,indexOf(decl,"#include"))+types+fvf);
  const tables=[
    ["IDirect3D9",17,"factory",["QueryInterface","AddRef","Release","CreateDevice",
      "GetAdapterCount","GetAdapterMonitor","GetAdapterDisplayMode","GetAdapterIdentifier",
      "GetAdapterModeCount","EnumAdapterModes","GetDeviceCaps","CheckDeviceType","CheckDeviceFormat",
      "CheckDeviceMultiSampleType","CheckDepthStencilMatch","CheckDeviceFormatConversion"]],
    ["IDirect3DDevice9",119,"device",["QueryInterface","AddRef","Release","GetDirect3D","TestCooperativeLevel",
      "GetDeviceCaps","GetDisplayMode","GetCreationParameters","GetSwapChain","GetNumberOfSwapChains",
      "CreateVertexDeclaration","SetVertexDeclaration","GetVertexDeclaration",
      "CreateTexture","GetTexture","SetTexture","UpdateTexture","GetAvailableTextureMem",
      "GetBackBuffer","GetRenderTarget","GetDepthStencilSurface","SetRenderTarget","SetDepthStencilSurface",
      "Clear","BeginScene","EndScene","SetFVF","GetFVF","SetTransform","GetTransform","SetRenderState","GetRenderState","SetScissorRect","GetScissorRect","SetViewport","GetViewport","DrawPrimitiveUP","Present","Reset",
      "CreateVertexBuffer","SetStreamSource","GetStreamSource","DrawPrimitive",
      "CreateIndexBuffer","SetIndices","GetIndices","DrawIndexedPrimitive"]],
    ["IDirect3DVertexDeclaration9",5,"declaration",["QueryInterface","AddRef","Release","GetDevice","GetDeclaration"]],
    ["IDirect3DSurface9",17,"surface",["QueryInterface","AddRef","Release","GetDevice",
      "GetType","GetContainer","GetDesc","LockRect","UnlockRect"]],
    ["IDirect3DTexture9",22,"texture",["QueryInterface","AddRef","Release","GetDevice","GetType",
      "GetLevelCount","GetLevelDesc","GetSurfaceLevel","LockRect","UnlockRect","AddDirtyRect",
      "GetLOD","SetLOD","SetPriority","GetPriority","PreLoad","GetAutoGenFilterType"]],
    ["IDirect3DSwapChain9",10,"swap",["QueryInterface","AddRef","Release","GetDevice",
      "GetBackBuffer","GetDisplayMode","GetPresentParameters","Present"]],
    ["IDirect3DVertexBuffer9",14,"vertex",["QueryInterface","AddRef","Release","GetDevice",
      "GetType","Lock","Unlock","GetDesc"]],
    ["IDirect3DIndexBuffer9",14,"index",["QueryInterface","AddRef","Release","GetDevice",
      "GetType","Lock","Unlock","GetDesc"]],
  ];
  const out=[];
  for (const [type,count,prefix,implemented] of tables) {
    const body=sdk.match(new RegExp("struct "+type+"Vtbl\\s*\\{([^}]+)\\}"))?.[1];
    if (!body) throw Error("Missing Zig SDK vtable for "+type);
    const entries=[...body.matchAll(/\b([A-Za-z_]\w*)\s+\([^*;]+\*\s*(\w+)\)\(([^;]+)\)\s*;/g)];
    if (entries.length!==count || implemented.some(name=>!entries.some(entry=>entry[2]===name)))
      throw Error("Unexpected Zig SDK ABI shape for "+type+" ("+entries.length+")");
    for (const [,result,name,args] of entries) {
      if (implemented.includes(name)) continue;
      let body = "{ return D3DERR_NOTAVAILABLE; }";
      if (result !== "HRESULT") {
        body = result === "void" ? "{}" : "{ return 0; }";
        if (!runtime) body = "{ fixture_unsupported(); }";
      }
      out.push("static "+result+" WINAPI "+prefix+"_"+name+"("+args+")"+body);
    }
    out.push("static const "+type+"Vtbl "+prefix+"_vtbl={"+entries.map(([, , name])=> "."+name+"="+prefix+"_"+name).join(",")+"};");
  }
  writeFileSync(join(work,"d3d9-vtables.inc"),out.join("\n"));
  run("cc",...target,"-std=c23","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-iquote",work,"-c",join(import.meta.dirname,"fixture.c"),"-o","d3d9-fixture.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/out:d3d9.dll","/implib:d3d9-fixture.lib",
    "/export:Direct3DCreate9","d3d9-fixture.obj","guest-gui.obj","kernel32.lib","user32.lib");
}
