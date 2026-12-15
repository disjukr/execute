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
  prepareStateDefaults(work);
  const tables=[
    ["IDirect3D9",17,"factory",["QueryInterface","AddRef","Release","CreateDevice",
      "GetAdapterCount","GetAdapterMonitor","GetAdapterDisplayMode","GetAdapterIdentifier",
      "GetAdapterModeCount","EnumAdapterModes","GetDeviceCaps","CheckDeviceType","CheckDeviceFormat",
      "CheckDeviceMultiSampleType","CheckDepthStencilMatch","CheckDeviceFormatConversion"]],
    ["IDirect3DDevice9",119,"device",["QueryInterface","AddRef","Release","GetDirect3D","TestCooperativeLevel",
      "GetDeviceCaps","GetDisplayMode","GetCreationParameters","GetSwapChain","GetNumberOfSwapChains",
      "CreateVertexDeclaration","SetVertexDeclaration","GetVertexDeclaration",
      "CreateTexture","GetTexture","SetTexture","UpdateTexture","GetAvailableTextureMem",
      "CreateStateBlock","BeginStateBlock","EndStateBlock",
      "SetSamplerState","GetSamplerState","SetTextureStageState","GetTextureStageState","SetMaterial","GetMaterial",
      "SetLight","GetLight","LightEnable","GetLightEnable",
      "SetVertexShader","GetVertexShader","SetPixelShader","GetPixelShader",
      "GetBackBuffer","GetRenderTarget","GetDepthStencilSurface","SetRenderTarget","SetDepthStencilSurface",
      "Clear","BeginScene","EndScene","SetFVF","GetFVF","SetTransform","GetTransform","SetRenderState","GetRenderState","SetScissorRect","GetScissorRect","SetViewport","GetViewport","DrawPrimitiveUP","DrawIndexedPrimitiveUP","Present","Reset",
      "CreateVertexBuffer","SetStreamSource","GetStreamSource","DrawPrimitive",
      "CreateIndexBuffer","SetIndices","GetIndices","DrawIndexedPrimitive"]],
    ["IDirect3DStateBlock9",6,"block",["QueryInterface","AddRef","Release","GetDevice","Capture","Apply"]],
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
    "-Werror","-DD3D9_RUNTIME="+Number(runtime),"-iquote",work,"-c",join(import.meta.dirname,"fixture.c"),"-o","d3d9-fixture.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/out:d3d9.dll","/implib:d3d9-fixture.lib",
    "/export:Direct3DCreate9","d3d9-fixture.obj","guest-gui.obj","kernel32.lib","user32.lib");
}

// Wine's state groups, defaults and enum values are the source of truth.
// Its texture stage numbers are dense, unlike the public D3D9 enum.
function prepareStateDefaults(work) {
  const wine=join(import.meta.dirname,"../../../vendor/wine");
  const file=readText(join(wine,"dlls/wined3d/stateblock.c"));
  const header=readText(join(wine,"include/wine/wined3d.h"));
  const groups=file.slice(indexOf(file,"static const DWORD pixel_states_render"),
    indexOf(file,"static void transpose_matrix"));
  const defaults=file.slice(indexOf(file,"static void init_default_render_states"),
    indexOf(file,"static void state_init_default"))
    .replace(", const struct wined3d_d3d_info *d3d_info","")
    .replace("d3d_info->limits.pointsize_max","1.0f")
    .replace(/ *TRACE\([^;]+;\n/,"");
  const device=readText(join(wine,"dlls/wined3d/device.c"));
  const lightStart=indexOf(device,"const struct wined3d_light WINED3D_default_light =");
  const light=device.slice(lightStart,indexOf(device,"};",lightStart)+2)
    .replace("const struct wined3d_light","static const D3DLIGHT9")
    .replace("WINED3D_LIGHT_DIRECTIONAL","D3DLIGHT_DIRECTIONAL");
  const code=(groups+defaults)
    .replaceAll(/WINED3D_TSS_(\w+)/g,(_,state)=>"D3DTSS_"+state.replaceAll("_",""))
    .replaceAll("WINED3DTA_","D3DTA_");
  const constants=new Set(code.match(/\bWINED3D_(?:RS|SAMP|ZB|FILL|SHADE|BLEND|CULL|CMP|FOG|STENCIL|MCS|VBF|PATCH|DEGREE|TOP|TTFF|TADDRESS|TEXF)_\w+/g));
  const values=[...header.matchAll(/^\s*(WINED3D_\w+)\s*=\s*(0x[\da-f]+|\d+),/gmi)]
    .filter(([,id])=>constants.has(id)).map(([,id,value])=>"    "+id+" = "+value+",");
  if(values.length!==constants.size) throw Error("Unexpected Wine D3D state enum");
  writeFileSync(join(work,"wine-d3d9-state.inc"),[
    file.slice(0,indexOf(file,"#include")),
    header.slice(indexOf(header,"struct wined3d_line_pattern\n{"),indexOf(header,"struct wined3d_rect_patch_info")),
    "enum {",...values,"};",
    "#define WINEHIGHEST_RENDER_STATE D3DRS_BLENDOPALPHA",
    "#define WINED3D_HIGHEST_TEXTURE_STATE D3DTSS_CONSTANT",
    "#define WINED3D_HIGHEST_SAMPLER_STATE D3DSAMP_DMAPOFFSET",
    "#define WINED3D_MAX_COMBINED_SAMPLERS 21",
    light,code,
  ].join("\n"));
}
