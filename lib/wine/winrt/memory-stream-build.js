import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { indexOf, readText } from "../../build-tools.js";
import { declareInspectableInterface } from "./property-value-build.js";

export function writeMemoryStream(work) {
  const wine=resolve(import.meta.dirname,"../../../vendor/wine");
  const streams=readText(join(wine,"dlls/windows.storage/streams.c"));
  const macros=readText(join(wine,"dlls/windows.storage/private.h"));
  const idl=readText(join(wine,"include/windows.storage.streams.idl"))
    .replaceAll("Windows.Storage.Streams.","")
    .replaceAll("Windows.Foundation.IAsyncOperationWithProgress<IBuffer *, UINT32>", "IAsyncOperationWithProgress_IBuffer_UINT32")
    .replaceAll("Windows.Foundation.IAsyncOperationWithProgress<UINT32, UINT32>", "IAsyncOperationWithProgress_UINT32_UINT32")
    .replaceAll("Windows.Foundation.IAsyncOperation<boolean>", "IAsyncOperation_boolean")
    .replaceAll("] boolean *","] BOOLEAN *");
  const adapter=readText(join(import.meta.dirname,"memory-stream.h"));
  const foundation=readText(join(wine,"include/windows.foundation.idl"));
  const implementation=streams.slice(indexOf(streams,"struct memory_stream\n"))
    .replace("free( impl->buffer );", "{ free( impl->buffer ); free( impl ); }")
    .replace("IBuffer_Release( params->buffer );", "IBuffer_Release( params->buffer ); free( params );")
    .replace("static void memory_stream_read(", "static HRESULT memory_stream_read(")
    .replaceAll("    IBuffer_QueryInterface( buffer, &IID_IBufferByteAccess, (void **)&access );",
      "    HRESULT access_hr=IBuffer_QueryInterface( buffer, &IID_IBufferByteAccess, (void **)&access );\n    if (FAILED(access_hr)) return access_hr;")
    .replaceAll("    IBufferByteAccess_Buffer( access, &data );", "    access_hr=IBufferByteAccess_Buffer( access, &data );")
    .replaceAll("    IBufferByteAccess_Release( access );", "    IBufferByteAccess_Release( access );\n    if (FAILED(access_hr)) return access_hr;")
    .replace("    memcpy( data,", "    if (count) memcpy( data,")
    .replace("    IBuffer_put_Length(", "    return IBuffer_put_Length(")
    .replace("    memory_stream_read( impl, params->buffer, params->count );",
      "    if (FAILED(hr=memory_stream_read(impl,params->buffer,params->count))) return hr;")
    .replace("    IBuffer_get_Length( buffer, &length );","    if (FAILED(hr=IBuffer_get_Length(buffer,&length))) return hr;")
    .replace("    async_operation_buffer_uint32_create(", "    HRESULT status=async_operation_buffer_uint32_create(")
    .replace("IUnknown_Release( &params->IUnknown_iface );\n\n    return S_OK;",
      "IUnknown_Release( &params->IUnknown_iface );\n    return status;");
  writeFileSync(join(work,"wine-memory-stream.inc"),[
    streams.slice(0,indexOf(streams,"#include")),
    "typedef IInspectable IAsyncOperationWithProgress_IBuffer_UINT32, IAsyncOperationWithProgress_UINT32_UINT32, IAsyncOperation_boolean;",
    "typedef int InputStreamOptions;",
    declareInspectableInterface(foundation,"IClosable"),
    ...["IBuffer","IInputStream","IOutputStream","IRandomAccessStream"].map(type=>declareInspectableInterface(idl,type)),
    macros.slice(indexOf(macros,"#define DEFINE_IINSPECTABLE_("),macros.lastIndexOf("#endif")),
    adapter,
    implementation,
    ...["DEFINE_IINSPECTABLE_", "DEFINE_IINSPECTABLE", "DEFINE_IINSPECTABLE_OUTER", "DEFINE_ASYNC_PARAMS",
      ...Array.from(adapter.matchAll(/^#define (\w+)/gm),match=>match[1])].map(name=>"#undef "+name),
  ].join("\n"));
}
