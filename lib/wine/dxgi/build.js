// Compile only the independently usable Wine DXGI enumeration frontend. This
// runtime build adds browser adapter discovery. Additional graphics paths are opt-in.
import {copyFileSync,mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {runCommand} from "../../build-tools.js";
import {emitD3D11FixtureVtables} from "./d3d11-fixture-build.js";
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

export function buildDxgiFactory(zig,wine,work,out,{runtime=false,browserSurface=false,typedTexture2D=false,d3d11ComFixture=false,d3d11RtvFixture=false,d3d11VertexFixture=false,d3d11ShaderFixture=false,d3d11BindingFixture=false,d3d11IoFixture=false,d3d11DrawFixture=false,d3d11ReadbackFixture=false,dxgiHwndFixture=false}={}) {
  mkdirSync(work,{recursive:true});
  if (typedTexture2D && !browserSurface) throw Error("D3D11 typed texture leaf requires the opt-in browser surface");
  if (d3d11ComFixture && !typedTexture2D) throw Error("D3D11 COM fixture requires its checked texture adapter");
  if (d3d11RtvFixture && !d3d11ComFixture) throw Error("D3D11 RTV needs the explicit COM fixture");
  if (d3d11ReadbackFixture && !d3d11RtvFixture) throw Error("D3D11 readback needs the explicit RTV fixture");
  if (dxgiHwndFixture && !d3d11RtvFixture) throw Error("DXGI HWND swapchain needs the explicit RTV fixture");
  if (d3d11VertexFixture && !d3d11ComFixture) throw Error("D3D11 vertex buffer needs the explicit COM fixture");
  if (d3d11ShaderFixture && !d3d11ComFixture) throw Error("D3D11 shader needs the explicit COM fixture");
  if (d3d11DrawFixture && (!d3d11IoFixture || !d3d11BindingFixture)) throw Error("D3D11 Draw test needs explicit shader and I/O bindings");
  if (d3d11IoFixture && (!d3d11VertexFixture || !d3d11RtvFixture)) throw Error("D3D11 I/O test needs explicit vertex buffers and render targets");
  if (d3d11BindingFixture && !d3d11ShaderFixture) throw Error("D3D11 binding test needs the explicit SDK shaders");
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
      .replaceAll("impl_from_IWineDXGIAdapter","dxgi_adapter_impl")
      .replaceAll("IWineDXGIAdapter","IDXGIAdapter4")).join("\n\n");
  }
  writeFileSync(join(work,"wine-dxgi-com.inc"),[
    notice(factory),
    adapt(factory,["dxgi_factory_AddRef","dxgi_factory_GetParent","dxgi_factory_SetPrivateData",
      "dxgi_factory_SetPrivateDataInterface","dxgi_factory_GetPrivateData","dxgi_factory_EnumAdapters"]),
    adapt(factory,["dxgi_factory_EnumAdapterByLuid"])
      .replace("    adapter_index = 0;", "    *adapter = NULL;\n    adapter_index = 0;")
      .replace("            ++adapter_index;\n            continue;",
        "            IDXGIAdapter1_Release(adapter1);\n            return hr;")
      .replace('    WARN("Adapter could not be found.\\n");\n    return DXGI_ERROR_NOT_FOUND;', "    return hr;"),
    notice(adapter),
    adapt(adapter,["dxgi_adapter_AddRef","dxgi_adapter_SetPrivateData",
      "dxgi_adapter_SetPrivateDataInterface","dxgi_adapter_GetPrivateData","dxgi_adapter_GetParent",
      "dxgi_adapter_GetDesc","dxgi_adapter_GetDesc1","dxgi_adapter_GetDesc2","dxgi_adapter_GetDesc3"]),
    notice(main),
    adapt(main,["CreateDXGIFactory","CreateDXGIFactory1","CreateDXGIFactory2"]),
  ].join("\n\n"));
  if (typedTexture2D) {
    const d3dTexture=read(wine,"dlls/d3d11/texture.c"),d3dUtils=read(wine,"dlls/d3d11/utils.c");
    writeFileSync(join(work,"wine-d3d11-texture-shape.inc"),[
      notice(d3dUtils),func(d3dUtils,"d3d11_bind_flags_are_gpu_read_only"),
      notice(d3dTexture),func(d3dTexture,"is_gdi_compatible_texture"),
      notice(header),func(header,"wined3d_log2i"),
    ].join("\n\n"));
  }
  if (d3d11ComFixture) {
    const device=read(wine,"dlls/d3d11/device.c"), texture=read(wine,"dlls/d3d11/texture.c");
    const fullContextAddRef=func(device,"d3d11_device_context_AddRef");
    const match=fullContextAddRef.match(/    if \(refcount == 1\)\n    \{\n([\s\S]+?)\n    \}/);
    if (!match) throw Error("Pinned Wine immediate-context refcount pattern changed");
    writeFileSync(join(work,"wine-d3d11-fixture-com.inc"),[
      notice(device),
      ...["QueryInterface","AddRef","Release"].map(name=>func(device,"d3d11_device_"+name)
        .replaceAll("ID3D11Device5","ID3D11Device").replaceAll("struct d3d_device","struct browser_device")
        .replaceAll("impl_from_ID3D11Device","d3d_device_impl")
        .replaceAll("device->outer_unk","(IUnknown *)&device->iface").replaceAll("d3d11_device_","d3d_device_")),
      fullContextAddRef.replaceAll("ID3D11DeviceContext4","ID3D11DeviceContext")
        .replaceAll("d3d11_device_context_AddRef","d3d_context_AddRef")
        .replaceAll("struct d3d11_device_context","struct fixture_context")
        .replaceAll("impl_from_ID3D11DeviceContext","d3d_context_impl")
        .replace(match[1],"        ID3D11Device_AddRef(&context->device->d3d_iface);"),
      notice(texture),
      func(texture,"d3d11_texture2d_GetType").replace("d3d11_texture2d_","d3d_texture_"),
    ].join("\n\n"));
    if (d3d11RtvFixture) {
      const view=read(wine,"dlls/d3d11/view.c");
      writeFileSync(join(work,"wine-d3d11-rtv.inc"),[
        notice(view),
        ...["GetResource","GetDesc"].map(name=>func(view,"d3d11_rendertarget_view_"+name)
          .replaceAll("struct d3d_rendertarget_view","struct fixture_target")
          .replaceAll("impl_from_ID3D11RenderTargetView","d3d_target_impl")
          .replaceAll("d3d11_rendertarget_view_","d3d_target_")),
      ].join("\n\n"));
    }
    if (d3d11VertexFixture) {
      const buffer=read(wine,"dlls/d3d11/buffer.c");
      writeFileSync(join(work,"wine-d3d11-buffer.inc"),[
        notice(buffer),
        ...["GetType","GetDesc"].map(name=>func(buffer,"d3d11_buffer_"+name)
          .replaceAll("struct d3d_buffer","struct fixture_buffer")
          .replaceAll("impl_from_ID3D11Buffer","d3d_buffer_impl")
          .replaceAll("d3d11_buffer_","d3d_buffer_")),
      ].join("\n\n"));
    }
    emitD3D11FixtureVtables(zig,work,d3d11RtvFixture,d3d11VertexFixture,d3d11ShaderFixture,d3d11BindingFixture,d3d11IoFixture,d3d11DrawFixture,d3d11ReadbackFixture);
  }
  writeFileSync(join(work,"dxgi-kernel32.def"),"LIBRARY kernel32.dll\nEXPORTS\n"
    +(runtime ? "GetModuleHandleW\nGetProcAddress\nLoadLibraryW\nFreeLibrary\n" : "")
    +"GetProcessHeap\nHeapAlloc\nHeapFree\nEnterCriticalSection\nLeaveCriticalSection\nCloseHandle\nDuplicateHandle\nSetEvent\n" + (d3d11ComFixture ? "ExitProcess\n" : ""));
  const run=(...args)=>runCommand([zig,...args],work);
  if(browserSurface) buildBuiltins(zig,wine,work);
  run("dlltool","-m","i386:x86-64","-d","dxgi-kernel32.def","-l","dxgi-kernel32.lib");
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror",...(runtime ? ["-DEXECUTE_DXGI_RUNTIME"] : []),...(browserSurface ? ["-DEXECUTE_DXGI_BROWSER_SURFACE"] : []),
    ...(typedTexture2D ? ["-DEXECUTE_DXGI_TYPED_TEXTURE"] : []),
    ...(d3d11ComFixture ? ["-DEXECUTE_D3D11_COM_FIXTURE"] : []),
    ...(d3d11RtvFixture ? ["-DEXECUTE_D3D11_RTV_FIXTURE"] : []),
    ...(d3d11ReadbackFixture ? ["-DEXECUTE_D3D11_READBACK_FIXTURE"] : []),
    ...(dxgiHwndFixture ? ["-DEXECUTE_DXGI_HWND_FIXTURE"] : []),
    ...(d3d11VertexFixture ? ["-DEXECUTE_D3D11_VERTEX_FIXTURE"] : []),
    ...(d3d11ShaderFixture ? ["-DEXECUTE_D3D11_SHADER_FIXTURE"] : []),
    ...(d3d11BindingFixture ? ["-DEXECUTE_D3D11_BINDING_FIXTURE"] : []),
    ...(d3d11IoFixture ? ["-DEXECUTE_D3D11_IO_FIXTURE"] : []),
    ...(d3d11DrawFixture ? ["-DEXECUTE_D3D11_DRAW_FIXTURE"] : []),"-I",work,"-idirafter",join(wine,"include"),"-c",join(import.meta.dirname,"factory.c"),"-o","factory.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:"+out,"/implib:dxgi-factory.lib","/export:CreateDXGIFactory","/export:CreateDXGIFactory1","/export:CreateDXGIFactory2",
    ...(runtime ? (browserSurface ? [] : [join(work,"../guest-gui.obj")]) : ["/export:ExecuteDxgiSetAdapter"]),"factory.obj","dxgi-kernel32.lib",
    ...(browserSurface ? ["/export:ExecuteDxgiCreateDevice","/export:ExecuteDxgiPresentSurface","/export:ExecuteDxgiAttestDevice",
      "/export:ExecuteDxgiFreezeSurface","/export:ExecuteDxgiFreezeSurfaceWithAlpha","/export:ExecuteDxgiDropSnapshot","guest-gui.obj"] : []),
    ...(typedTexture2D ? ["/export:ExecuteDxgiCreateD3D11Texture2D","/export:ExecuteDxgiUploadD3D11Texture2D"] : []),
    ...(d3d11ComFixture ? ["/export:ExecuteDxgiCreateD3D11FixtureDevice"] : []),
    ...(d3d11BindingFixture ? ["/export:ExecuteDxgiValidateBoundShadersFixture"] : []));
}

// Build a separate SDK preview. Its narrow COM surface must never replace
// the System32 DLLs selected by packaged applications.
export function buildD3D11Preview(zig,wine,work,out) {
  mkdirSync(out,{recursive:true});
  copyFileSync(join(import.meta.dirname,"../../browser/graphics/dxbc-worker.js"),join(out,"dxbc-worker.js"));
  buildDxgiFactory(zig,wine,work,join(out,"dxgi.dll"),{
    runtime:true,browserSurface:true,typedTexture2D:true,d3d11ComFixture:true,
    d3d11RtvFixture:true,d3d11VertexFixture:true,d3d11ShaderFixture:true,
    d3d11BindingFixture:true,d3d11IoFixture:true,d3d11DrawFixture:true,
    d3d11ReadbackFixture:true,dxgiHwndFixture:true,
  });
  const dcomp=join(import.meta.dirname,"../dlls/dcomp");
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-Werror","-DEXECUTE_TEST_DCOMP_BROWSER_TEXTURE",
    "-DEXECUTE_TEST_DCOMP_D3D11_COM","-DEXECUTE_TEST_DCOMP_D3D11_RTV",
    "-c",dcomp+".c","-o","dcomp.obj"],work);
  runCommand([zig,"lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
    "/out:"+join(out,"dcomp.dll"),"/implib:dcomp.lib","/def:"+dcomp+".def",
    "dcomp.obj","guest-gui.obj","dxgi-factory.lib","kernel32.lib"],work);
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
    "-fno-stack-protector","-Werror","-c",join(import.meta.dirname,"device-entry.c"),"-o","entry.obj"],work);
  runCommand([zig,"lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:"+join(out,"d3d11.dll"),"/export:D3D11CreateDevice","/export:D3D11CreateDeviceAndSwapChain",
    "entry.obj","dxgi-factory.lib"],work);
}
