import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { indexOf, readText } from "../../build-tools.js";
import { declareInspectableInterface } from "./property-value-build.js";

export function writeMemoryStream(work) {
  const wine=resolve(import.meta.dirname,"../../../vendor/wine");
  const buffer=readText(join(wine,"dlls/wintypes/buffer.c"));
  const writer=readText(join(wine,"dlls/wintypes/storage.c"));
  const streams=readText(join(wine,"dlls/windows.storage/streams.c"));
  const macros=readText(join(wine,"dlls/windows.storage/private.h"));
  const idl=readText(join(wine,"include/windows.storage.streams.idl"))
    .replaceAll("Windows.Storage.Streams.","")
    .replaceAll("Windows.Foundation.IAsyncOperationWithProgress<IBuffer *, UINT32>", "IAsyncOperationWithProgress_IBuffer_UINT32")
    .replaceAll("Windows.Foundation.IAsyncOperationWithProgress<UINT32, UINT32>", "IAsyncOperationWithProgress_UINT32_UINT32")
    .replaceAll("Windows.Foundation.IAsyncOperation<boolean>", "IAsyncOperation_boolean")
    .replace(/\b(Buffer|DataWriter) \*\*/g,"I$1 **")
    .replaceAll("DataWriterStoreOperation **","IAsyncOperation_UINT32 **")
    .replaceAll("] boolean *","] BOOLEAN *");
  const adapter=readText(join(import.meta.dirname,"memory-stream.h"));
  const foundation=readText(join(wine,"include/windows.foundation.idl"));
  const implementation=streams.slice(indexOf(streams,"struct memory_stream\n"))
    .replace(/(memory_stream_output_FlushAsync\([^]*?)return E_NOTIMPL;/,"$1return stream_flush(operation);")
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
    "typedef int InputStreamOptions, UnicodeEncoding, ByteOrder; typedef IInspectable IAsyncOperation_UINT32;",
    declareInspectableInterface(foundation,"IClosable"),
    ...["IBuffer","IBufferFactory","IInputStream","IOutputStream","IRandomAccessStream","IDataWriter","IDataWriterFactory"].map(type=>declareInspectableInterface(idl,type)),
    macros.slice(indexOf(macros,"#define DEFINE_IINSPECTABLE_("),macros.lastIndexOf("#endif")),
    adapter,
    implementation,
    buffer.slice(0,indexOf(buffer,"#include")),
    buffer.slice(indexOf(buffer,"struct buffer_factory_statics\n"))
      .replaceAll("IInspectable_AddRef( *out );","IInspectable_AddRef( (IInspectable *)*out );")
      .replaceAll("impl_from_IActivationFactory","buffer_from_IActivationFactory")
      .replaceAll(/\bfactory_/g,"buffer_activation_"),
    writer.slice(0,indexOf(writer,"#include")),
    writer.slice(indexOf(writer,"static HRESULT buffer_create("),indexOf(writer,"DEFINE_IASYNCOPERATION(IAsyncOperation_UINT32,"))
      .replace("    BOOL storing;", "    BOOL storing,closed;\n    IClosable IClosable_iface;"),
    readText(join(import.meta.dirname,"writer-operation.h")),
    writer.slice(indexOf(writer,"static HRESULT data_writer_init_buffer("))
      .replace("    impl->IDataWriter_iface.lpVtbl = &data_writer_vtbl;",
        "    impl->IClosable_iface.lpVtbl=&writer_close_vtbl;\n$&")
      .replace("    if (IsEqualGUID(iid, &IID_IUnknown)",
        "    if (IsEqualGUID(iid,&IID_IClosable)) { IDataWriter_AddRef(iface); *out=&impl_from_IDataWriter(iface)->IClosable_iface; return S_OK; }\n$&")
      .replace(/static HRESULT WINAPI data_writer_(?:Write|Store|Flush|Detach)\w+\(IDataWriter \*iface,[^;]+?\n\{/g,
        "$&\n    if (impl_from_IDataWriter(iface)->closed) return RO_E_CLOSED;")
      .replace(/(data_writer_FlushAsync\([^]*?)return E_NOTIMPL;/,"$1return impl->stream->lpVtbl->FlushAsync(impl->stream,operation);")
      .replace("memcpy(data, impl->data, pos);", "memcpy(data, impl->data, pos);\n        IBuffer_put_Length(buffer,pos);"),
    ...["DEFINE_IINSPECTABLE_", "DEFINE_IINSPECTABLE", "DEFINE_IINSPECTABLE_OUTER", "DEFINE_ASYNC_PARAMS",
      ...Array.from(adapter.matchAll(/^#define (\w+)/gm),match=>match[1])].map(name=>"#undef "+name),
  ].join("\n"));
}
