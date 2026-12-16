// D3D8 and DirectDraw/D3D7 share Execute's D3D9 renderer and swap-chain ownership.
import {copyFileSync,readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {outputOf,runCommand} from "../../build-tools.js";
import {legacyTables} from "./legacy-tables.mjs";

const com=["QueryInterface","AddRef","Release"];
const states=["SetRenderState","GetRenderState","SetTextureStageState","GetTextureStageState",
  "Clear","BeginScene","EndScene","SetTransform","GetTransform","SetViewport","GetViewport",
  "SetMaterial","GetMaterial","SetLight","GetLight","LightEnable","GetLightEnable","GetDirect3D"];
const d3d8=[
  ["IDirect3D8",16,"factory",[...com,"GetAdapterCount","GetAdapterMonitor","GetAdapterIdentifier",
    "GetAdapterDisplayMode","GetAdapterModeCount","EnumAdapterModes","CheckDeviceType","CheckDeviceFormat",
    "CheckDeviceMultiSampleType","CheckDepthStencilMatch","GetDeviceCaps","CreateDevice"]],
  ["IDirect3DDevice8",97,"device",[...com,...states,"TestCooperativeLevel","GetDeviceCaps","GetDisplayMode",
    "GetCreationParameters","GetAvailableTextureMem","Reset","Present","GetVertexShader","SetVertexShader",
    "SetPixelShader","GetPixelShader","DrawPrimitiveUP","DrawIndexedPrimitiveUP",
    "GetBackBuffer","GetRenderTarget","CreateImageSurface","CopyRects"]],
  ["IDirect3DSurface8",11,"surface",[...com,"GetDevice","GetContainer","GetDesc","LockRect","UnlockRect"]],
];

const ddraw=[
  ["IDirectDraw7",30,"dd",[...com,"SetCooperativeLevel","CreateSurface","CreateClipper",
    "GetDisplayMode","TestCooperativeLevel"]],
  ["IDirectDrawClipper",9,"clipper",[...com,"SetHWnd","GetHWnd","Initialize"]],
  ["IDirectDrawSurface7",49,"surface",[...com,"AddAttachedSurface","DeleteAttachedSurface","GetAttachedSurface",
    "SetClipper","GetClipper","GetPixelFormat","GetSurfaceDesc","GetCaps","IsLost","Restore","GetDDInterface",
    "Blt","Lock","Unlock","GetDC","ReleaseDC"]],
  ["IDirect3D7",8,"d3d",[...com,"EnumZBufferFormats","CreateDevice"]],
  ["IDirect3DDevice7",49,"device",[...com,...states,"DrawPrimitive","DrawIndexedPrimitive","GetRenderTarget"]],
];

export function buildLegacyDevices(zig,work,assets) {
  const run=(...args)=>runCommand([zig,...args],work);
  const target=["-target","x86_64-windows-gnu"];
  const compile=name=>run("cc",...target,"-std=c23","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-Werror","-iquote",work,"-c",join(import.meta.dirname,name+".c"),"-o",name+".obj");
  compile("legacy-device");
  function link(name,exports,libs) {
    compile(name);
    run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/out:"+name+".dll",
      ...exports.map(e=>"/export:"+e),name+".obj","legacy-device.obj","d3d9-fixture.lib","kernel32.lib",...libs);
    copyFileSync(join(work,name+".dll"),join(assets,name+".dll"));
  }
  function build(name,headers,tables,exports,libs=[]) {
    const sdkFile=name+"-sdk.c";
    writeFileSync(join(work,sdkFile),headers.map(h=>"#include <"+h+".h>\n").join(""));
    const sdk=outputOf([zig,"cc",...target,"-E","-P",sdkFile],work);
    writeFileSync(join(work,name+"-vtables.inc"),legacyTables(sdk,tables,true,
      name==="ddraw" ? "DDERR_UNSUPPORTED" : "D3DERR_NOTAVAILABLE"));
    link(name,exports,libs);
  }
  build("d3d8",["d3d8"],d3d8,["Direct3DCreate8","DebugSetMute"]);
  build("ddraw",["ddraw","d3d"],ddraw,["DirectDrawCreateEx","DirectDrawCreateClipper"],["user32.lib","gdi32.lib"]);
  const gl=readFileSync(join(import.meta.dirname,"opengl32.c"),"utf8");
  const exports=[...gl.matchAll(/^[\w *]+\b(?:APIENTRY|WINAPI) ((?:wgl|gl)\w+)\(/gm)].map(m=>m[1]);
  link("opengl32",["wglChoosePixelFormat",...exports],["user32.lib","gdi32.lib","msvcrt.lib"]);
}
