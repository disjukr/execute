// SPDX-License-Identifier: LGPL-2.1-or-later
// Use the same DXBC root signature writer and checksum as Wine's vkd3d.
// Validate every COM method against the target SDK, including hidden result
// pointers on aggregate-returning C methods.
import {readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {runCommand,outputOf} from "../../build-tools.js";
import {legacyTables} from "../d3d9/legacy-tables.mjs";

const com=["QueryInterface","AddRef","Release"];
const object=[...com,"SetName"];
const child=[...object,"GetDevice"];
const tables=[
  ["ID3D12Device",44,"dev",[...object,"GetNodeCount","GetDeviceRemovedReason","CreateCommandQueue",
    "CreateCommandAllocator","CreateCommandList","CreateDescriptorHeap","GetDescriptorHandleIncrementSize",
    "CreateCommittedResource","CreateRenderTargetView","CreateDepthStencilView","CreateFence",
    "CreateRootSignature","CreateGraphicsPipelineState"]],
  ["ID3D12CommandQueue",19,"queue",[...child,"ExecuteCommandLists","Signal","Wait","GetDesc"]],
  ["ID3D12CommandAllocator",9,"alloc",[...child,"Reset"]],
  ["ID3D12GraphicsCommandList",60,"list",[...child,"GetType","Close","Reset","SetPipelineState","ResourceBarrier",
    "SetGraphicsRootSignature","SetGraphicsRootConstantBufferView","RSSetViewports","RSSetScissorRects",
    "IASetPrimitiveTopology","IASetVertexBuffers","IASetIndexBuffer","OMSetRenderTargets",
    "ClearRenderTargetView","ClearDepthStencilView","DrawInstanced","DrawIndexedInstanced"]],
  ["ID3D12Resource",15,"res",[...child,"GetDesc","GetGPUVirtualAddress","GetHeapProperties","Map","Unmap"]],
  ["ID3D12DescriptorHeap",11,"heap",[...child,"GetDesc","GetCPUDescriptorHandleForHeapStart"]],
  ["ID3D12Fence",11,"fence",[...child,"GetCompletedValue","SetEventOnCompletion","Signal"]],
  ["ID3D12PipelineState",9,"pso",child],
  ["ID3D12RootSignature",8,"root",child],
  ["IDXGISwapChain3",40,"swap",[...com,"GetParent","GetDevice","GetBuffer","Present","Present1","GetDesc",
    "GetDesc1","GetHwnd","GetFullscreenState","GetCurrentBackBufferIndex","GetLastPresentCount"]],
  ["ID3D10Blob",5,"blob",[...com,"GetBufferPointer","GetBufferSize"]],
];
function section(source,start,end) {
  const a=source.indexOf(start),b=source.indexOf(end,a+start.length);
  if (a<0 || b<0) throw Error("Missing vkd3d section "+start);
  return source.slice(a,b);
}
export function buildD3D12(zig,wine,work,out) {
  const run=(...args)=>runCommand([zig,...args],work);
  const target=["-target","x86_64-windows-gnu"];
  const vkd3d=join(wine,"libs/vkd3d");
  const shader=name=>readFileSync(join(vkd3d,"libs/vkd3d-shader",name+".c"),"utf8").replaceAll("\r\n","\n");
  const dxbc=shader("dxbc");
  writeFileSync(join(work,"vkd3d-root-writer.inc"),[
    shader("checksum").replace('#include "vkd3d_shader_private.h"',''),
    section(dxbc,"#define DXBC_CHECKSUM_SKIP_BYTE_COUNT","void dxbc_writer_init("),
    section(dxbc,"static unsigned int versioned_root_signature_get_parameter_count(","static void free_descriptor_ranges(")
      .replace("if (context.buffer.status)","if ((ret=context.buffer.status))"),
  ].join("\n"));
  writeFileSync(join(work,"d3d12-sdk.c"),"#include <d3d12.h>\n#include <dxgi1_4.h>\n");
  const sdk=outputOf([zig,"cc",...target,"-E","-P","d3d12-sdk.c"],work);
  writeFileSync(join(work,"d3d12-vtables.inc"),legacyTables(sdk,tables,true,"E_NOTIMPL",prefix=>
    prefix==="list" ? "{ list_error(This,E_NOTIMPL); }" : "{ unsupported(This); }"));
  run("cc",...target,"-std=c23","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector","-Werror",
    "-iquote",work,"-I",join(vkd3d,"include"),"-c",join(import.meta.dirname,"d3d12.c"),"-o","d3d12.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:"+join(out,"d3d12.dll"),"/implib:d3d12.lib","/export:D3D12CreateDevice","/export:D3D12SerializeRootSignature",
    "d3d12.obj","d3d11.lib","kernel32.lib","msvcrt.lib");
}
