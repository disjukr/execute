// Build-only SDK vtable checker for a private AMD64 texture-lifecycle fixture.
import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {outputOf} from "../../build-tools.js";

export function emitD3D11FixtureVtables(zig, work, renderTarget, vertexBuffer, shader, bindings, io, draw, readback, runtime) {
  const source = join(work, "d3d11-fixture-sdk.c");
  writeFileSync(source, (runtime && draw ? "#include <d3d10.h>\n" : "") + "#include <d3d11_4.h>\n");
  const expanded = outputOf([zig, "cc", "-target", "x86_64-windows-gnu", "-E", "-P", source], work);
  const spec = {
    ID3D11Device: {prefix: "d3d_device", count: 43, methods: [
      "QueryInterface","AddRef","Release","CreateTexture2D","CreateShaderResourceView","GetImmediateContext","GetDeviceRemovedReason",
      "GetFeatureLevel","GetCreationFlags","CheckFormatSupport","CheckFeatureSupport",
      ...(runtime && draw ? ["CheckMultisampleQualityLevels"] : []),
      "GetPrivateData","SetPrivateData","SetPrivateDataInterface",
      ...(renderTarget ? ["CreateRenderTargetView"] : []),
      ...(vertexBuffer ? ["CreateBuffer"] : []),
      ...(shader ? ["CreateVertexShader","CreatePixelShader","CreateInputLayout"] : []),
    ]},
    ID3D11DeviceContext: {prefix: "d3d_context", count: 115, methods: [
      "QueryInterface","AddRef","Release","GetDevice","GetType","GetContextFlags","Flush","UpdateSubresource",
      "GetPrivateData","SetPrivateData","SetPrivateDataInterface",
      ...(renderTarget ? ["ClearRenderTargetView","CopyResource","CopySubresourceRegion"] : []),
      ...(readback ? ["Map","Unmap"] : []),
      ...(bindings ? ["IASetInputLayout","IAGetInputLayout","VSSetShader","VSGetShader",
        "PSSetShader","PSGetShader"] : []),
      ...(io ? ["IASetVertexBuffers","IAGetVertexBuffers","IASetPrimitiveTopology","IAGetPrimitiveTopology",
        "OMSetRenderTargets","OMGetRenderTargets"] : []),
      ...(draw ? ["RSSetViewports","Draw"] : []),
      ...(bindings || io ? ["ClearState"] : []),
    ]},
    ID3D11Texture2D: {prefix: "d3d_texture", count: 11, methods: [
      "QueryInterface","AddRef","Release","GetDevice","GetType","GetDesc",
      "GetPrivateData","SetPrivateData","SetPrivateDataInterface",
    ]},
  };
  if (renderTarget) {
    spec.ID3D11RenderTargetView = {prefix:"d3d_target",count:9,methods:[
      "QueryInterface","AddRef","Release","GetDevice","GetResource","GetDesc",
      "GetPrivateData","SetPrivateData","SetPrivateDataInterface",
    ]};
  }
  if (vertexBuffer) {
    spec.ID3D11Buffer = {prefix:"d3d_buffer",count:11,methods:[
      "QueryInterface","AddRef","Release","GetDevice","GetType","GetDesc",
      "GetPrivateData","SetPrivateData","SetPrivateDataInterface",
    ]};
  }
  if (shader) {
    for (const [type,prefix] of [
      ["ID3D11VertexShader","d3d_vs"],["ID3D11PixelShader","d3d_ps"],["ID3D11InputLayout","d3d_layout"],
    ]) {
      spec[type]={prefix,count:7,methods:[
        "QueryInterface","AddRef","Release","GetDevice","GetPrivateData","SetPrivateData","SetPrivateDataInterface",
      ]};
    }
  }
  if (runtime && draw) {
    spec.ID3D11Device.methods.push("CreateTexture3D","CreateQuery");
    spec.ID3D11DeviceContext.methods.push("Begin","End","GetData","ResolveSubresource");
    spec.ID3D11Texture3D={prefix:"d3d_volume",count:11,
      methods:[...spec.ID3D11Texture2D.methods,"SetEvictionPriority","GetEvictionPriority"]};
    spec.ID3D10Device={prefix:"d10",count:98,methods:[
      "QueryInterface","AddRef","Release","GetDeviceRemovedReason","GetCreationFlags","CheckFormatSupport",
      "GetPrivateData","SetPrivateData","SetPrivateDataInterface","ClearState","Flush",
      "CreateBuffer","CreateTexture2D","CreateRenderTargetView","CreateDepthStencilView",
      "CreateVertexShader","CreatePixelShader","CreateInputLayout","CreateRasterizerState","CreateDepthStencilState",
      "IASetInputLayout","IASetVertexBuffers","IASetPrimitiveTopology","IASetIndexBuffer",
      "VSSetShader","PSSetShader","VSSetConstantBuffers","PSSetConstantBuffers","OMSetRenderTargets",
      "CreateBlendState","CreateSamplerState","OMSetBlendState","PSSetSamplers",
      "OMSetDepthStencilState","RSSetState","RSSetViewports","RSSetScissorRects","ClearRenderTargetView",
      "ClearDepthStencilView","Draw","DrawIndexed","CopyResource","CopySubresourceRegion","UpdateSubresource",
    ]};
    const child=["QueryInterface","AddRef","Release","GetDevice","GetPrivateData","SetPrivateData","SetPrivateDataInterface"];
    spec.ID3D11VideoDevice1={prefix:"video_device",count:24,methods:[
      "QueryInterface","AddRef","Release","SetPrivateData","SetPrivateDataInterface",
      "GetVideoDecoderProfileCount","GetVideoDecoderProfile","CheckVideoDecoderFormat",
      "GetVideoDecoderConfigCount","GetVideoDecoderConfig","GetVideoDecoderCaps",
      "CreateVideoDecoder","CreateVideoDecoderOutputView","CreateVideoProcessorEnumerator","CreateVideoProcessor",
      "CreateVideoProcessorInputView","CreateVideoProcessorOutputView",
    ]};
    spec.ID3D11VideoContext1={prefix:"video_context",count:79,methods:[...child,
      "GetDecoderBuffer","ReleaseDecoderBuffer","DecoderBeginFrame","DecoderEndFrame",
      "SubmitDecoderBuffers","SubmitDecoderBuffers1","VideoProcessorBlt",
      ...["Set","Get"].flatMap(action=>["OutputTargetRect","OutputBackgroundColor","OutputColorSpace1",
        "StreamSourceRect","StreamDestRect","StreamColorSpace1","StreamAutoProcessingMode","StreamFrameFormat"]
        .map(name=>"VideoProcessor"+action+name))]};
    spec.ID3D11VideoDecoder={prefix:"video_decoder",count:9,methods:[...child,"GetCreationParameters","GetDriverHandle"]};
    spec.ID3D11VideoDecoderOutputView={prefix:"video_view",count:9,methods:[...child,"GetResource","GetDesc"]};
    spec.ID3D11VideoProcessorEnumerator={prefix:"video_enum",count:13,methods:[...child,
      "GetVideoProcessorContentDesc","CheckVideoProcessorFormat","GetVideoProcessorCaps",
      "GetVideoProcessorRateConversionCaps"]};
    spec.ID3D11VideoProcessor={prefix:"video_processor",count:9,methods:[...child,"GetContentDesc","GetRateConversionCaps"]};
    spec.ID3D11VideoProcessorInputView={prefix:"video_input",count:9,methods:[...child,"GetResource","GetDesc"]};
    spec.ID3D11VideoProcessorOutputView={prefix:"video_output",count:9,methods:[...child,"GetResource","GetDesc"]};
    spec.ID3D11DepthStencilView={prefix:"d3d_dsv",count:9,methods:spec.ID3D11RenderTargetView.methods};
    spec.ID3D11Device.methods.push("CreateDepthStencilView","OpenSharedResource","CreateBlendState","CreateSamplerState","CreateRasterizerState","CreateDepthStencilState");
    spec.ID3D11DeviceContext.methods.push("GenerateMips","ClearDepthStencilView","DrawIndexed","DrawInstanced","DrawIndexedInstanced","IASetIndexBuffer","IAGetIndexBuffer",
      "OMSetBlendState","OMSetDepthStencilState","RSSetState","RSSetScissorRects","SOSetTargets","SOGetTargets",
      "RSGetState","RSGetViewports","RSGetScissorRects","OMGetBlendState","OMGetDepthStencilState",
      ...["VS","PS","GS","DS","HS","CS"].flatMap(stage=>["ConstantBuffers","Samplers","ShaderResources"]
        .flatMap(kind=>[stage+"Set"+kind,stage+"Get"+kind])),
      "GSGetShader","GSSetShader","HSGetShader","HSSetShader",
      "DSGetShader","DSSetShader","CSGetShader","CSSetShader");
  }
  const out = ["/* SDK ABI: only exact typed vtable entries for the explicit fixture. */"];
  for (const [type, {prefix, count, methods}] of Object.entries(spec)) {
    const match = expanded.match(new RegExp("typedef struct " + type + "Vtbl\\s*\\{([^}]+)\\}"));
    if (!match) throw Error("Cannot read Zig SDK vtable: " + type);
    const entries = [...match[1].matchAll(/\b([A-Za-z_]\w*)\s+\([^*;]+\*\s*(\w+)\)\(([^;]+)\)\s*;/g)];
    if (entries.length !== count || methods.some(name => !entries.some(e => e[2] === name))) {
      throw Error("Unrecognized SDK vtable shape: " + type + " (" + entries.length + ")");
    }

    for (const [, result, name, args] of entries) {
      if (methods.includes(name)) continue;
      // HRESULT returns explicit unsupported; void/non-HRESULT methods have
      // no honest failure value and must never silently succeed. This only
      // terminates the opt-in guest probe, never the browser or real OS.
      out.push("static " + result + " WINAPI " + prefix + "_" + name + "(" + args + ")\n" +
        "{ " + (result === "HRESULT" ? "return E_NOTIMPL;" : "d3d_fixture_unsupported();") + " }");
    }
    if (type==="ID3D11Device" || type==="ID3D11DeviceContext") {
      const derived=type+(count===43?"5":"4"), extended=expanded.match(new RegExp("typedef struct " + derived + "Vtbl\\s*\\{([^}]+)\\}"));
      const slots=[...extended[1].matchAll(/\b([A-Za-z_]\w*)\s+\([^*;]+\*\s*(\w+)\)\(([^;]+)\)\s*;/g)];
      if (slots.length!==(count===43 ? 69 : 149) || entries.some((e,j)=>slots[j][2]!==e[2]))
        throw Error("Unexpected SDK vtable "+derived+" "+slots.length);
      const extra=slots.slice(count);
      for (const [,result,name,args] of extra) {
        if (runtime && draw && ["OpenSharedResource1","UpdateSubresource1","CopySubresourceRegion1"].includes(name)) continue;
        if (name==="DiscardResource" || name==="DiscardView" || name==="RegisterDeviceRemovedEvent" || name==="UnregisterDeviceRemoved" || name==="SwapDeviceContextState" || name==="GetImmediateContext1" || name==="CreateDeviceContextState") continue;
        out.push("static "+result+" WINAPI "+prefix+"_"+name+"("+args+") { "+
          (result==="HRESULT"?"return E_NOTIMPL;":"d3d_fixture_unsupported();")+" }");
      }
      out.push("static const struct { "+type+"Vtbl base; "+
        extra.map(([, ,n])=>"__typeof__(&"+prefix+"_"+n+") "+n+";").join(" ")+
        "} "+prefix+"_extended={{\n"+
        entries.map(([, ,n])=>"    ."+n+"="+prefix+"_"+n+",").join("\n")+"\n},"+
        extra.map(([, ,n])=>prefix+"_"+n).join(",")+"};"+
        "\n_Static_assert(sizeof("+prefix+"_extended)==sizeof("+derived+"Vtbl), \"ABI size\");");
      continue;
    }
    out.push("static const " + type + "Vtbl " + prefix + "_vtbl={\n" +
      entries.map(([, , name]) => "    ." + name + "=" + prefix + "_" + name + ",").join("\n") + "\n};");
  }
  writeFileSync(join(work, "d3d11-fixture-vtables.inc"), out.join("\n") + "\n");
}
