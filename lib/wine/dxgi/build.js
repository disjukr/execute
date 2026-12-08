// Compile only the independently usable Wine DXGI enumeration frontend. This
// module is not included in an Execute runtime unless an opt-in fixture loads it.
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {runCommand} from "../../build-tools.js";
import {buildBuiltins} from "../../process/builtins-pe.js";

function read(wine,path) { return readFileSync(join(wine,path),"utf8"); }
function span(source,first,last) {
  const start=source.indexOf(first), end=source.indexOf(last,start+first.length);
  if (start<0 || end<0) throw Error("Could not extract pinned Wine code: "+first);
  return source.slice(start,end);
}
function func(source,name) {
  const start=source.match(new RegExp("^[^\\n]*\\b"+name+"\\([^;]*?\\n\\{","m"));
  if (!start) throw Error("Could not extract pinned Wine function: "+name);
  const end=source.indexOf("\n}",start.index+start[0].length);
  if(end<0) throw Error("Unterminated pinned Wine function: "+name);
  return source.slice(start.index,end+2);
}
const notice=source=>source.slice(0,source.indexOf("*/")+2);

export function buildDxgiFactory(zig,wine,work,out,{browserSurface=false}={}) {
  mkdirSync(work,{recursive:true});
  const header=read(wine,"include/wine/wined3d.h");
  const utils=read(wine,"dlls/dxgi/utils.c");
  writeFileSync(join(work,"wine-dxgi-private.inc"), [
    notice(header),
    span(header,"struct wined3d_private_store\n{","typedef HRESULT (CDECL *wined3d_device_reset_cb)"),
    span(header,"static inline void wined3d_private_store_init(","HRESULT __cdecl wined3d_blend_state_create("),
    notice(utils),
    ...["dxgi_get_private_data","dxgi_set_private_data","dxgi_set_private_data_interface"].map(n=>func(utils,n)),
  ].join("\n\n"));
  const factory=read(wine,"dlls/dxgi/factory.c");
  const adapter=read(wine,"dlls/dxgi/adapter.c");
  const main=read(wine,"dlls/dxgi/dxgi_main.c");
  function adapt(source,names) {
    return names.map(n=>func(source,n).replaceAll("IWineDXGIFactory","IDXGIFactory1")
      .replaceAll("IWineDXGIAdapter","IDXGIAdapter1")).join("\n\n");
  }
  writeFileSync(join(work,"wine-dxgi-com.inc"),[
    notice(factory),
    adapt(factory,["dxgi_factory_AddRef","dxgi_factory_GetParent","dxgi_factory_SetPrivateData",
      "dxgi_factory_SetPrivateDataInterface","dxgi_factory_GetPrivateData","dxgi_factory_EnumAdapters"]),
    notice(adapter),
    adapt(adapter,["dxgi_adapter_AddRef","dxgi_adapter_SetPrivateData",
      "dxgi_adapter_SetPrivateDataInterface","dxgi_adapter_GetPrivateData","dxgi_adapter_GetParent"]),
    notice(main),
    adapt(main,["CreateDXGIFactory","CreateDXGIFactory1"]),
  ].join("\n\n"));
  writeFileSync(join(work,"dxgi-kernel32.def"),"LIBRARY kernel32.dll\nEXPORTS\n"
    +"GetProcessHeap\nHeapAlloc\nHeapFree\nEnterCriticalSection\nLeaveCriticalSection\n");
  const run=(...args)=>runCommand([zig,...args],work);
  if(browserSurface) buildBuiltins(zig,wine,work);
  run("dlltool","-m","i386:x86-64","-d","dxgi-kernel32.def","-l","dxgi-kernel32.lib");
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror",...(browserSurface ? ["-DEXECUTE_DXGI_BROWSER_SURFACE"] : []),"-I",work,"-idirafter",join(wine,"include"),"-c",join(import.meta.dirname,"factory.c"),"-o","factory.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:"+out,"/implib:dxgi-factory.lib","/export:CreateDXGIFactory","/export:CreateDXGIFactory1",
    "/export:ExecuteDxgiSetAdapter","factory.obj","dxgi-kernel32.lib",
    ...(browserSurface ? ["/export:ExecuteDxgiCreateDevice","/export:ExecuteDxgiPresentSurface","/export:ExecuteDxgiAttestDevice",
      "/export:ExecuteDxgiFreezeSurface","/export:ExecuteDxgiDropSnapshot","guest-gui.obj"] : []));
}
