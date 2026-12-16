// Build the AMD64 and i386 Direct3D 9 frontends from the SDK vtables.
import {legacyTables} from "./legacy-tables.mjs";
import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf,outputOf,readText,runCommand} from "../../build-tools.js";
// Reuse the Wine profiler state and validator interface as a unit. Wine's
// validator exposes the COM ABI but does not implement shader validation.
function runtimeExports(work,i386) {
  const dir=join(import.meta.dirname,"../../../vendor/wine/dlls/d3d9");
  const main=readText(join(dir,"d3d9_main.c")).replaceAll("\r","");
  writeFileSync(join(work,"wine-d3d9-exports.inc"),
    main.slice(0,indexOf(main,"#include"))+
    main.slice(indexOf(main,"static int D3DPERF_event_level"),indexOf(main,"IDirect3D9 * WINAPI DECLSPEC_HOTPATCH Direct3DCreate9("))+
    main.slice(indexOf(main,"/* The callback is called on any error"),indexOf(main,"void d3d9_resource_cleanup(")));
  const exports=[];
  const spec=readText(join(dir,"d3d9.spec"));
  for (const [,name,args] of spec.matchAll(/^@ stdcall (D3DPERF_\w+|DebugSetMute|Direct3DShaderValidatorCreate9)\(([^)]*)\)/gm)) {
    const bytes=args ? args.split(" ").length*4 : 0;
    exports.push("/export:"+name+(i386 ? "=_"+name+"@"+bytes : ""));
  }
  if (exports.length!==9) throw Error("Unexpected Wine D3D9 exports");
  return exports;
}

export function buildD3D9Fixture(zig,work,{runtime=false,i386=false}={}) {
  const run=(...args)=>runCommand([zig,...args],work);
  const target=["-target",i386 ? "x86-windows-gnu" : "x86_64-windows-gnu"];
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
  const swap=readText(join(import.meta.dirname,"../../../vendor/wine/dlls/wined3d/swapchain.c")).replaceAll("\r","");
  writeFileSync(join(work,"wine-d3d9-fullscreen.inc"),swap.slice(indexOf(swap,"static LONG fullscreen_style("),
    indexOf(swap,"struct wined3d_window_state\n{")));
  if (i386) {
    const device=readText(join(import.meta.dirname,"../../../vendor/wine/dlls/d3d9/device.c")).replaceAll("\r","");
    writeFileSync(join(work,"wine-d3d9-fpu.inc"),device.slice(0,indexOf(device,"#include"))+
      device.slice(indexOf(device,"static void setup_fpu(void)"),indexOf(device,"HRESULT device_init(")));
  }
  prepareStateDefaults(work);
  const diagnostics=runtime ? runtimeExports(work,i386) : [];
  const tables=[
    ["IDirect3D9",17,"factory",["QueryInterface","AddRef","Release","CreateDevice",
      "GetAdapterCount","GetAdapterMonitor","GetAdapterDisplayMode","GetAdapterIdentifier",
      "GetAdapterModeCount","EnumAdapterModes","GetDeviceCaps","CheckDeviceType","CheckDeviceFormat",
      "CheckDeviceMultiSampleType","CheckDepthStencilMatch","CheckDeviceFormatConversion"]],
    ["IDirect3DDevice9",119,"device",["QueryInterface","AddRef","Release","GetDirect3D","TestCooperativeLevel",
      "GetDeviceCaps","GetDisplayMode","GetCreationParameters","GetSwapChain","GetNumberOfSwapChains",
      "GetSoftwareVertexProcessing","SetSoftwareVertexProcessing",
      "CreateVertexDeclaration","SetVertexDeclaration","GetVertexDeclaration",
      "CreateTexture","GetTexture","SetTexture","UpdateTexture","GetAvailableTextureMem","EvictManagedResources",
      "CreateStateBlock","BeginStateBlock","EndStateBlock","CreateQuery",
      "SetSamplerState","GetSamplerState","SetTextureStageState","GetTextureStageState","SetMaterial","GetMaterial",
      "SetLight","GetLight","LightEnable","GetLightEnable",
      "SetVertexShader","GetVertexShader","SetPixelShader","GetPixelShader",
      "GetBackBuffer","GetRenderTarget","GetDepthStencilSurface","SetRenderTarget","SetDepthStencilSurface",
      "CreateRenderTarget","CreateDepthStencilSurface","CreateOffscreenPlainSurface","GetRenderTargetData",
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
    ["IDirect3DQuery9",8,"query",["QueryInterface","AddRef","Release","GetDevice","GetType","GetDataSize","Issue","GetData"]],
    ["IDirect3DSwapChain9",10,"swap",["QueryInterface","AddRef","Release","GetDevice",
      "GetBackBuffer","GetDisplayMode","GetPresentParameters","Present"]],
    ["IDirect3DVertexBuffer9",14,"vertex",["QueryInterface","AddRef","Release","GetDevice",
      "GetType","Lock","Unlock","GetDesc"]],
    ["IDirect3DIndexBuffer9",14,"index",["QueryInterface","AddRef","Release","GetDevice",
      "GetType","Lock","Unlock","GetDesc"]],
  ];
  writeFileSync(join(work,"d3d9-vtables.inc"),legacyTables(sdk,tables,runtime));
  run("cc",...target,"-std=c23","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-DD3D9_RUNTIME="+Number(runtime),"-iquote",work,"-c",join(import.meta.dirname,"fixture.c"),"-o","d3d9-fixture.obj");
  if (i386) {
    run("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x67900000",
      "/out:i386-d3d9.dll","/implib:i386-d3d9.lib","/export:Direct3DCreate9=_Direct3DCreate9@4",
      ...diagnostics,
      ...(runtime ? Array.from({length:8},(_,i)=>"/export:ExecuteLoadDxt"+(24+i)+"=_ExecuteLoadDxt"+(24+i)+"@40") : []),
      "d3d9-fixture.obj",
      "guest-gui-32.obj","i386-kernel32.lib","graphics-user32.lib","i386-msvcrt.lib");
  } else {
    run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/out:d3d9.dll","/implib:d3d9-fixture.lib",
      "/export:Direct3DCreate9",...diagnostics,
      "d3d9-fixture.obj","guest-gui.obj","kernel32.lib","user32.lib");
  }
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
