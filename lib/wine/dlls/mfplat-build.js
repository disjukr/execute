// SPDX-License-Identifier: LGPL-2.1-or-later
import {readFileSync, writeFileSync} from "node:fs";
import {join} from "node:path";

// Use Wine's Media Foundation COM objects independently of native capture,
// work queue scheduling, video representations and the sample allocator.
export function writeMediaFoundation(wine,work) {
  function source(file) {
    const text=readFileSync(join(wine,"dlls/mfplat",file),"utf8").replaceAll("\r\n","\n");
    return (start,stop)=>{
      const i=text.indexOf(start),j=text.indexOf(stop,i+1);
      if (i<0 || j<0) throw Error("Cannot locate Wine MFPlat section "+start);
      return text.slice(i,j);
    };
  }
  const header=source("mfplat_private.h"),main=source("main.c");
  const media=source("mediatype.c"),sample=source("sample.c");
  const queue=source("../rtworkq/queue.c");
  const mfAsync=text=>text.replaceAll("IRtwqAsync","IMFAsync")
    .replaceAll("RTWQASYNCRESULT","MFASYNCRESULT");
  writeFileSync(join(work,"wine-mf-objects.inc"),[
    readFileSync(join(wine,"include/wine/list.h"),"utf8"),
    header("struct attribute\n{","extern unsigned int mf_format_get_stride"),
    main("static inline struct attributes *impl_from_IMFAttributes","#define ATTRIBUTES_STORE_MAGIC")
      .replace("PropVariantCompareEx(&attribute->value, value, PVCU_DEFAULT, PVCF_DEFAULT)",
        "compare_attribute(&attribute->value, value)")
      .replace("PropVariantToBuffer(&attribute->value, buf, size)",
        "copy_blob(&attribute->value, buf, size)"),
    media("struct media_type\n{","static struct media_type *impl_from_IMFMediaType"),
    media("static struct media_type *impl_from_IMFMediaType","static struct media_type *impl_from_IMFVideoMediaType"),
    media("static inline struct stream_desc *impl_from_IMFStreamDescriptor","static HRESULT WINAPI mediatype_QueryInterface"),
    media("static HRESULT WINAPI mediatype_QueryInterface","static HRESULT WINAPI mediatype_GetRepresentation")
      .replace(/    if \(IsEqualGUID\(&major,[\s\S]*?else if \(IsEqualIID\(riid, &IID_IMFMediaType\)/,
        "    if (IsEqualIID(riid, &IID_IMFMediaType)"),
    "static HRESULT WINAPI mediatype_GetRepresentation(IMFMediaType *type,GUID id,void **out)\n" +
      "{ if (!out) return E_POINTER; *out=NULL; return MF_E_UNSUPPORTED_REPRESENTATION; }",
    media("static HRESULT WINAPI mediatype_FreeRepresentation","static HRESULT WINAPI video_mediatype_QueryInterface"),
    media("static HRESULT create_media_type(","static HRESULT WINAPI stream_descriptor_QueryInterface")
      .replace(/^    object->IMF(Video|Audio)MediaType_iface.*$/gm,""),
    media("static HRESULT WINAPI stream_descriptor_QueryInterface","struct uncompressed_video_format\n{"),
    media("static const UINT32 default_channel_mask","static GUID get_am_subtype_for_mf_subtype"),
    media("static UINT32 media_type_get_uint32","HRESULT WINAPI MFCreateVideoMediaTypeFromSubtype"),
    sample("enum sample_prop_flags","struct sample_allocator\n{").replace("IRtwqAsyncResult *","void *"),
    sample("static struct sample *impl_from_IMFSample(","static ULONG WINAPI sample_tracked_Release"),
    sample("static HRESULT WINAPI sample_GetItem(","static HRESULT WINAPI tracked_sample_QueryInterface"),
    sample("HRESULT WINAPI MFCreateSample(","\n}")+"\n}",
    main("struct media_event\n{","struct event_queue\n{"),
    mfAsync(queue("struct async_result\n{","static void free_async_result(")),
    mfAsync(queue("static HRESULT WINAPI async_result_QueryInterface","HRESULT WINAPI RtwqCreateAsyncResult("))
      .replace(/if \(!async_result_cache_push\(result\)\)\s+free_async_result\(result\);/,"free(result);")
      .replace("static HRESULT create_async_result(","HRESULT WINAPI MFCreateAsyncResult(")
      .replace("if (!(result = async_result_cache_pop()))","")
      .replace("RtwqLockPlatform();",""),
    mfAsync(main("struct event_queue\n{","struct collection\n{"))
      .replace("RtwqCreateAsyncResult(","MFCreateAsyncResult(")
      .replace("queue->notified = TRUE;\n    RtwqPutWorkItem(MFASYNC_CALLBACK_QUEUE_STANDARD, 0, queue->subscriber);",
        "queue->notified = queue_callback(queue->subscriber);"),
    // One reference belongs to the shared slot, regardless of the number of
    // locks. MFLockDXGIDeviceManager gives each caller its own reference.
    main("struct shared_dxgi_manager\n{","/*\n * MFllMulDiv")
      .replace("        IMFDXGIDeviceManager_Release(shared_dm.manager);\n        if (!--shared_dm.locks)\n        {",
        "        if (!--shared_dm.locks)\n        {\n            IMFDXGIDeviceManager_Release(shared_dm.manager);"),
    main("HRESULT WINAPI MFSerializeAttributesToStream(","\n}")+"\n}",
    main("struct transform_activate\n{","struct system_clock\n{")
      .replace("IClassFactory *factory;","UINT codec;"),
    main("static struct transform_activate *impl_from_IMFActivate","static HRESULT WINAPI transform_activate_ActivateObject")
      .replace(/        if \(activate->factory\)\s+IClassFactory_Release\(activate->factory\);/,"")
      .replace("IMFTransform_Release(activate->transform);","shutdown_encoder(activate->transform);"),
    main("static HRESULT WINAPI transform_activate_ActivateObject","HRESULT WINAPI MFCreateTransformActivate(")
      .replace(/    if \(!activate->transform\)[\s\S]+?    if \(activate->transform\)/,
        "    if (!activate->transform) hr = create_encoder(activate->codec, &activate->transform);\n" +
        "    if (activate->transform)")
      .replace("    CLSID clsid;","")
      .replace("IMFTransform_Release(activate->transform);","shutdown_encoder(activate->transform);")
      .replace("IClassFactory *factory,","UINT codec,")
      .replace(/    object->factory = factory;\s+if \(object->factory\)\s+IClassFactory_AddRef\(object->factory\);/,
        "    object->codec = codec;"),
  ].join("\n"));
}
