// Compile only the independently usable Wine DXGI enumeration frontend. This
// runtime build adds browser adapter discovery. Additional graphics paths are opt-in.
import {copyFileSync,mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {runCommand,outputOf} from "../../build-tools.js";
import {emitD3D11FixtureVtables} from "./d3d11-fixture-build.js";
import {buildD3D12} from "./d3d12-build.js";
import {buildBuiltins} from "../../process/builtins-pe.js";

export const dxbcFiles=["dxbc-worker.js","sm4.js","sm4-io.js"];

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
        "#ifdef EXECUTE_ATLAS_DRAW",
        func(view,"set_rtv_desc_from_resource"),
        func(view,"normalize_rtv_desc"),
        "#endif",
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
    if (runtime && d3d11DrawFixture) {
      const utils=read(wine,"dlls/d3d11/utils.c"),buffer=read(wine,"dlls/d3d11/buffer.c"),texture=read(wine,"dlls/d3d11/texture.c");
      writeFileSync(join(work,"wine-d3d10-children.inc"),[
        notice(utils),func(utils,"d3d11_resource_misc_flags_from_d3d10_resource_misc_flags"),
        func(utils,"d3d10_resource_misc_flags_from_d3d11_resource_misc_flags"),
        ...[["buffer",buffer],["texture2d",texture]].flatMap(([name,source])=>[
          notice(source), ...["GetType","SetEvictionPriority","GetEvictionPriority"]
            .map(method=>func(source,"d3d10_"+name+"_"+method)),
        ]),
      ].join("\n"));
    }
    emitD3D11FixtureVtables(zig,work,d3d11RtvFixture,d3d11VertexFixture,d3d11ShaderFixture,d3d11BindingFixture,d3d11IoFixture,d3d11DrawFixture,d3d11ReadbackFixture,runtime);
  }
  writeFileSync(join(work,"dxgi-kernel32.def"),"LIBRARY kernel32.dll\nEXPORTS\n"
    +(runtime ? "GetModuleHandleW\nGetProcAddress\nLoadLibraryW\nFreeLibrary\n" : "")
    +"GetProcessHeap\nHeapAlloc\nHeapFree\nInitializeCriticalSection\nDeleteCriticalSection\nEnterCriticalSection\nLeaveCriticalSection\nCloseHandle\nDuplicateHandle\nCreateEventW\nHeapReAlloc\nSetEvent\n" + (d3d11ComFixture ? "ExitProcess\n" : ""));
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
      "/export:ExecuteDxgiCopyBgra","/export:ExecuteDxgiCopyCoverage","/export:ExecuteDxgiFreezeSurface","/export:ExecuteDxgiFreezeSurfaceWithAlpha","/export:ExecuteDxgiDropSnapshot","guest-gui.obj"] : []),
    ...(typedTexture2D ? ["/export:ExecuteDxgiCreateD3D11Texture2D","/export:ExecuteDxgiUploadD3D11Texture2D"] : []),
    ...(runtime && dxgiHwndFixture ? ["/export:ExecuteDxgiCompositionSurface"] : []),
    ...(d3d11ComFixture ? [runtime ? "/export:ExecuteDxgiCreateBrowserDevice" : "/export:ExecuteDxgiCreateD3D11FixtureDevice"] : []),
    ...(runtime && d3d11RtvFixture ? ["/export:ExecuteDxgiCreateLocalAtlas","/export:ExecuteDxgiPaint","/export:ExecuteDxgiPaintDib","/export:ExecuteDxgiBitmap","/export:ExecuteDxgiSampleBitmap","/export:ExecuteDxgiComposite"] : []),
    ...(d3d11BindingFixture ? ["/export:ExecuteDxgiValidateBoundShadersFixture"] : []));
}

// Build a separate SDK preview. Its narrow COM surface must never replace
// the System32 DLLs selected by packaged applications.
export function buildD3D11Preview(zig,wine,work,out) {
  mkdirSync(out,{recursive:true});
  for (const file of dxbcFiles)
    copyFileSync(join(import.meta.dirname,"../../browser/graphics",file),join(out,file));
  buildDxgiFactory(zig,wine,work,join(out,"dxgi.dll"),{
    runtime:true,browserSurface:true,typedTexture2D:true,d3d11ComFixture:true,
    d3d11RtvFixture:true,d3d11VertexFixture:true,d3d11ShaderFixture:true,
    d3d11BindingFixture:true,d3d11IoFixture:true,d3d11DrawFixture:true,
    d3d11ReadbackFixture:true,dxgiHwndFixture:true,
  });
  buildD3D10(zig,wine,work,out);
  buildD2DContext(zig,wine,work,out);
  const dcomp=join(import.meta.dirname,"../dlls/dcomp");
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-Werror","-DEXECUTE_TEST_DCOMP_BROWSER_TEXTURE",
    "-DEXECUTE_TEST_DCOMP_D3D11_COM","-DEXECUTE_TEST_DCOMP_D3D11_RTV","-DEXECUTE_DCOMP_SWAPCHAIN",
    "-c",dcomp+".c","-o","dcomp.obj"],work);
  runCommand([zig,"lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
    "/out:"+join(out,"dcomp.dll"),"/implib:dcomp.lib","/def:"+dcomp+".def",
    "dcomp.obj","guest-gui.obj","dxgi-factory.lib","kernel32.lib"],work);
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
    "-fno-stack-protector","-Werror","-c",join(import.meta.dirname,"device-entry.c"),"-o","entry.obj"],work);
  runCommand([zig,"lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:"+join(out,"d3d11.dll"),"/implib:d3d11.lib","/export:D3D11CreateDevice","/export:D3D11CreateDeviceAndSwapChain",
    "entry.obj","dxgi-factory.lib"],work);
  buildD3D12(zig,wine,work,out);
}

function buildD3D10(zig,wine,work,out) {
  const source=read(wine,"dlls/d3d10/d3d10_main.c");
  // Browser hardware adapters are provided by DXGI. Wine's native software
  // driver paths require loading a separate rasterizer into the host.
  const create=func(source,"d3d10_create_device");
  const drivers=span(create,"            case D3D10_DRIVER_TYPE_NULL:","            default:");
  writeFileSync(join(work,"wine-d3d10-entry.inc"),[
    notice(source),
    create.replace(drivers,"").replace(/            case D3D10_DRIVER_TYPE_WARP:[^]*?(?=            case D3D10_DRIVER_TYPE_HARDWARE:)/,"")
      .replace("    if (sdk_version", "    if (!device) return E_INVALIDARG;\n    *device = NULL;\n    if (sdk_version"),
    func(source,"D3D10CreateDevice"),
    func(source,"D3D10CreateDeviceAndSwapChain")
      .replace("    /* Avoid forwarding", "    if (!device || !swapchain) return E_INVALIDARG;\n    *swapchain = NULL;\n    /* Avoid forwarding"),
  ].join("\n"));
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-I",work,
    "-fno-stack-protector","-Werror","-c",join(import.meta.dirname,"d3d10-entry.c"),"-o","d3d10-entry.obj"],work);
  runCommand([zig,"lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:"+join(out,"d3d10.dll"),"/implib:d3d10.lib","/export:D3D10CreateDevice","/export:D3D10CreateDeviceAndSwapChain",
    "d3d10-entry.obj","dxgi-factory.lib"],work);
}

function buildD2DContext(zig,wine,work,out) {
  const sdk=join(work,"d2d-sdk.c");
  writeFileSync(sdk,"#define COBJMACROS\n#include <d2d1_1.h>\n");
  const expanded=outputOf([zig,"cc","-target","x86_64-windows-gnu","-E","-P",sdk],work);
  // Generate typed defaults for unsupported slots. Void operations defer
  // the error until EndDraw as required by the render-target interface.
  const methods={
    CreateCompatibleRenderTarget:"make_compatible",GetPixelSize:"context_pixels",GetSize:"context_size",
    GetPixelFormat:"context_format",GetMaximumBitmapSize:"context_limit",
    CreateBitmapBrush:"make_bitmap_brush",SaveDrawingState:"save_state",RestoreDrawingState:"restore_state",SetTransform:"set_transform",GetTransform:"get_transform",
    SetAntialiasMode:"set_aa",GetAntialiasMode:"get_aa",SetTags:"set_tags",GetTags:"get_tags",Flush:"flush_context",
    SetTextRenderingParams:"set_text_params",GetTextRenderingParams:"get_text_params",SetDpi:"set_dpi",GetDpi:"get_dpi",
    PushAxisAlignedClip:"push_clip",PopAxisAlignedClip:"pop_clip",CreateBitmap:"create_bitmap",DrawBitmap:"draw_bitmap",CreateSolidColorBrush:"create_solid",Clear:"clear",FillRectangle:"fill_rect",FillGeometry:"fill_geometry",DrawGeometry:"draw_geometry",DrawLine:"draw_line",
    SetTextAntialiasMode:"text_mode",GetTextAntialiasMode:"get_text_mode",DrawTextA:"d2d_device_context_DrawText",
    DrawTextLayout:"draw_layout",DrawGlyphRun:"draw_run",BeginDraw:"begin",EndDraw:"end"};
  const declarations=[];
  function table(type,base,known,forward=false) {
    const body=span(expanded,"typedef struct "+type+"Vtbl {","\n}");
    const entries=[...body.matchAll(/\b([A-Za-z_]\w*)\s+\([^*;]+\*\s*(\w+)\)\(([^;]+)\)\s*;/g)];
    if (entries.length!==body.split(";").length-2 || Object.keys(known).some(n=>!entries.some(e=>e[2]===n)))
      throw Error("Unexpected SDK shape "+type+" "+entries.length);
    const values=entries.map(([,result,name,args])=>{
      if (forward) {
        // MinGW defines a nested ID2D1RenderTarget vtable, including its
        // by-value size methods. Use its exact ABI for the bitmap tear-off.
        const rest=args.split(",").slice(1).map(a=>a.trim().match(/\w+$/)[0]);
        const symbol="compatible_"+name;
        declarations.push("static "+result+" WINAPI "+symbol+"("+args+") {"+
          "ID2D1RenderTarget *rt=compatible_target(This);"+
          (result==="void"?"":"return ")+"rt->lpVtbl->"+name+"("+["rt",...rest].join(",")+");}");
        return symbol;
      }
      if (known[name]) return known[name];
      const symbol=type+"_"+name+"_unsupported";
      const action=result==="HRESULT"?"return E_NOTIMPL;":
        "((struct context *)This)->error=E_NOTIMPL;"+(result==="void"?"":"return ("+result+"){0};");
      declarations.push("static "+result+" WINAPI "+symbol+"("+args+") {"+action+"}");
      return symbol;
    });
    return "{"+[base,...values].join(",\n")+"}";
  }
  const rt=table("ID2D1RenderTarget","{{query,retain,release},context_factory}",methods);
  const compatible=table("ID2D1RenderTarget","{{compatible_query,compatible_retain,compatible_release},compatible_factory}",{},true);
  const dc=table("ID2D1DCRenderTarget",rt,{BindDC:"bind_dc"});
  const context=table("ID2D1DeviceContext",rt,{SetPrimitiveBlend:"set_blend",GetPrimitiveBlend:"get_blend",SetUnitMode:"set_units",GetUnitMode:"get_units",GetGlyphRunWorldBounds:"glyph_bounds",GetDevice:"context_device",DrawGlyphRun:"context_run",
    DrawImage:"draw_image",DrawBitmap:"context_bitmap",CreateBitmapFromDxgiSurface:"surface_bitmap",SetTarget:"set_target",GetTarget:"get_target"});
  const geometry=table("ID2D1Geometry","{{path_query,retain,path_release},state_factory}",{GetBounds:"geometry_bounds",GetWidenedBounds:"widened_bounds",Simplify:"simplify_path",CombineWithGeometry:"combine_geometry"});
  const rectGeometry=geometry.replace("path_query,retain,path_release","rect_query,retain,rect_release");
  const rectangle=table("ID2D1RectangleGeometry",
    rectGeometry.replace("ID2D1Geometry_ComputeArea_unsupported","d2d_rectangle_geometry_ComputeArea"),
    {GetRect:"get_rectangle"});
  const rounded=table("ID2D1RoundedRectangleGeometry",rectGeometry,{GetRoundedRect:"get_rounded"});
  const pathTable=table("ID2D1PathGeometry",geometry,{Open:"path_open",Stream:"path_stream",GetFigureCount:"count_figures",GetSegmentCount:"count_segments"});
  const group=table("ID2D1GeometryGroup",geometry.replace("path_query,retain,path_release","group_query,retain,group_release"),
    {GetFillMode:"group_mode",GetSourceGeometryCount:"group_count",GetSourceGeometries:"group_sources"});
  const factory=table("ID2D1Factory","{factory_query,retain,factory_release}",{CreateDxgiSurfaceRenderTarget:"make_surface_target",CreateDCRenderTarget:"make_dc",CreateStrokeStyle:"make_stroke",CreateRectangleGeometry:"make_rectangle",CreateRoundedRectangleGeometry:"make_rounded",GetDesktopDpi:"desktop_dpi",CreateDrawingStateBlock:"make_state",CreatePathGeometry:"make_path",CreateGeometryGroup:"make_group"});
  const factory1=table("ID2D1Factory1",factory,{CreateDevice:"drawing_create",CreateStrokeStyle:"make_stroke1"});
  const device=table("ID2D1Device","{{drawing_query,retain,drawing_release},drawing_factory}",{
    CreateDeviceContext:"drawing_context",SetMaximumTextureMemory:"set_budget",GetMaximumTextureMemory:"get_budget",ClearResources:"clear_resources"});
  writeFileSync(join(work,"d2d-context.inc"),declarations.join("\n")+
    "\nstatic const ID2D1BitmapRenderTargetVtbl compatible_vt={"+compatible+",d2d_bitmap_render_target_GetBitmap};"+
    "\nstatic const ID2D1DCRenderTargetVtbl dc_vt="+dc+";\nstatic const ID2D1RectangleGeometryVtbl rect_vt="+rectangle+";\nstatic const ID2D1RoundedRectangleGeometryVtbl rounded_vt="+rounded+";\nstatic const ID2D1GeometryGroupVtbl group_vt="+group+";\nstatic const ID2D1PathGeometryVtbl path_vt="+pathTable+";\nstatic const ID2D1Factory1Vtbl factory_vt="+factory1+";\nstatic const struct drawing_table drawing_vt={"+device+",drawing_priority,set_drawing_priority,newer_context,newer_context,flush_drawing,drawing_dxgi,newer_context,newer_context,set_color_budget,get_color_budget};\nstatic const struct context_table4 context_vt={"+context+",{[0 ... D2D_SPRITES_SLOT-1]=context_unsupported,(__typeof__(&context_unsupported))make_sprites,(__typeof__(&context_unsupported))draw_sprites,[D2D_SPRITES_SLOT+2 ... 22]=context_unsupported}};\n");
  const sprites=read(wine,"dlls/d2d1/sprite_batch.c");
  const privateHeader=read(wine,"dlls/d2d1/d2d1_private.h");
  const geometrySource=read(wine,"dlls/d2d1/geometry.c");
  writeFileSync(join(work,"wine-d2d-area.inc"),[
    notice(geometrySource),
    func(privateHeader,"d2d_point_transform"),
    func(geometrySource,"d2d_triangle_area"),
    func(geometrySource,"d2d_rectangle_geometry_ComputeArea")
      .replace("ID2D1RectangleGeometry *iface","ID2D1Geometry *iface")
      .replace("struct d2d_geometry *geometry = impl_from_ID2D1RectangleGeometry(iface);",
        "if (!area) return E_INVALIDARG;")
      .replace("const D2D_RECT_F *rect = &geometry->u.rectangle.rect;",
        "const D2D1_RECT_F *rect = &((struct rectangle *)iface)->shape.rect;"),
  ].join("\n").replaceAll("fabsf(", "__builtin_fabsf("));
  const compatibleSource=read(wine,"dlls/d2d1/bitmap_render_target.c");
  // Wine's width, DPI and pixel format selection applies to both native
  // and browser textures. The allocation itself belongs to our D3D device.
  writeFileSync(join(work,"wine-compatible.inc"),[
    notice(compatibleSource),
    privateHeader.match(/struct d2d_bitmap_render_target\s*\{[^}]+\};/)[0],
    func(compatibleSource,"impl_from_ID2D1BitmapRenderTarget"),
    func(compatibleSource,"d2d_bitmap_render_target_GetBitmap")
      .replace("ID2D1Bitmap_AddRef(*bitmap = render_target->bitmap);",
        "if (!bitmap) return E_POINTER;\n    *bitmap = render_target->bitmap;\n    IUnknown_AddRef((IUnknown *)*bitmap);"),
    "struct compatible_parent { D2D1_RENDER_TARGET_PROPERTIES desc; D2D1_SIZE_U pixel_size; };",
    "static void compatible_description(const struct compatible_parent *parent_target,",
    "    const D2D1_SIZE_F *size,const D2D1_SIZE_U *pixel_size,const D2D1_PIXEL_FORMAT *pixel_format,",
    "    D2D1_RENDER_TARGET_PROPERTIES *desc,D2D1_SIZE_U *pixels) {",
    "    D2D1_RENDER_TARGET_PROPERTIES dxgi_rt_desc; D2D1_SIZE_U bitmap_size;",
    span(compatibleSource,"    dxgi_rt_desc.type = parent_target->desc.type;",
      "    if (FAILED(hr = d2d_d3d_create_render_target("),
    "    *desc=dxgi_rt_desc; *pixels=bitmap_size;","}",
  ].join("\n"));
  writeFileSync(join(work,"wine-sprite-batch.inc"),[
    notice(sprites),span(privateHeader,"struct d2d_sprite\n{","HRESULT d2d_sprite_batch_create("),
    func(privateHeader,"d2d_array_reserve"),
    span(sprites,"static inline struct d2d_sprite_batch *impl_from_ID2D1SpriteBatch(",
      "struct d2d_sprite_batch *unsafe_impl_from_ID2D1SpriteBatch("),
  ].join("\n"));
  const source=read(wine,"dlls/d2d1/device.c");
  const text=func(source,"d2d_device_context_DrawText")
    .replace("ID2D1DeviceContext6 *iface","ID2D1RenderTarget *iface")
    .replace("struct d2d_device_context *render_target = impl_from_ID2D1DeviceContext(iface);",
      "struct context *render_target=(struct context *)iface;")
    .replace("render_target->desc.dpiX / 96.0f","1.0f")
    .replace("render_target->drawing_state.transform","render_target->identity")
    .replaceAll("ERR(","render_target->error=hr; ERR(")
    .replace("ID2D1DeviceContext1_DrawTextLayout((ID2D1DeviceContext1 *)iface","draw_layout(iface");
  writeFileSync(join(work,"wine-d2d-draw.inc"),notice(source)+
    "\n#define TRACE(...)\n#define ERR(...)\n#define d2d_point_set(p,a,b) (*(p)=(D2D1_POINT_2F){a,b})\n"+text+"\n");
  const run=(...args)=>runCommand([zig,...args],work);
  const stroke=read(wine,"dlls/d2d1/stroke.c");
  const methodsText=stroke.slice(stroke.indexOf("static inline struct d2d_stroke_style"),stroke.indexOf("static const struct ID2D1StrokeStyle1Vtbl"));
  const entries=stroke.slice(stroke.indexOf("static const struct ID2D1StrokeStyle1Vtbl"),stroke.indexOf("struct d2d_stroke_style *unsafe_impl"));
  const fields=[...entries.matchAll(/    (d2d_stroke_style_\w+)/g)].map(([,name])=>"    __typeof__(&"+name+") "+name+";");
  if (fields.length!==14) throw Error("Unexpected Wine stroke style interface");
  writeFileSync(join(work,"wine-stroke.inc"),[notice(stroke),
    "struct ID2D1StrokeStyle1 { const struct ID2D1StrokeStyle1Vtbl *lpVtbl; };",
    privateHeader.match(/struct d2d_stroke_style\s*\{[^}]+\};/)[0],
    methodsText.replace("ID2D1StrokeStyle1_AddRef(iface);","InterlockedIncrement(&impl_from_ID2D1StrokeStyle1(iface)->refcount);"),
    "struct ID2D1StrokeStyle1Vtbl {",...fields,"};",entries,func(stroke,"d2d_stroke_style_init"),
  ].join("\n").replaceAll("IsEqualGUID(","equal(").replaceAll("free(","dispose(")
    .replace("calloc(dash_count, sizeof(*style->dashes))","allocate((SIZE_T)dash_count*sizeof(*style->dashes))"));
  const factorySource=read(wine,"dlls/d2d1/factory.c");
  const matrixFunctions=["D2D1MakeRotateMatrix","D2D1MakeSkewMatrix","D2D1IsMatrixInvertible","D2D1InvertMatrix"];
  writeFileSync(join(work,"wine-d2d-matrix.inc"),[
    notice(factorySource),
    func(read(wine,"dlls/d2d1/d2d1_private.h"),"d2d_matrix_invert").replaceAll("D2D_MATRIX_3X2_F","D2D1_MATRIX_3X2_F"),
    ...matrixFunctions.map(name=>func(factorySource,name)),
  ].join("\n"));
  writeFileSync(join(work,"d2d-math.def"),"LIBRARY ucrtbase.dll\nEXPORTS\nsinf\ncosf\nsqrtf\nceilf\ntan\nfmod\nmemcmp\nmemcpy\nmemset\n");
  run("dlltool","-m","i386:x86-64","-d","d2d-math.def","-l","d2d-math.lib");
  writeFileSync(join(work,"d2d-gdi.def"),"LIBRARY gdi32.dll\nEXPORTS\nBitBlt\nCreateDIBSection\nCreateCompatibleDC\nSelectObject\nDeleteObject\nDeleteDC\n");
  run("dlltool","-m","i386:x86-64","-d","d2d-gdi.def","-l","d2d-gdi.lib");
  writeFileSync(join(work,"dwrite.def"),"LIBRARY dwrite.dll\nEXPORTS\nDWriteCreateFactory\n");
  run("dlltool","-m","i386:x86-64","-d","dwrite.def","-l","dwrite.lib");
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-I",work,"-c",join(import.meta.dirname,"d2d-context.c"),"-o","d2d.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:"+join(out,"d2d1.dll"),"/implib:d2d1.lib","/export:D2D1CreateFactory,@1","/export:D2D1CreateDeviceContext,@8",
    ...matrixFunctions.map((name,i)=>"/export:"+name+",@"+(i+2)),"d2d.obj","guest-gui.obj","d2d-math.lib","dxgi-factory.lib","dxgi-kernel32.lib","kernel32.lib","dwrite.lib","d2d-gdi.lib");
}
