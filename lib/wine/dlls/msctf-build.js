import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { readText, indexOf } from "../../build-tools.js";

export function writeMsctf(wine, work, wineFunction) {
  writeFileSync(join(work,"wine-msctf-list.h"),readText(join(wine,"include/wine/list.h")));
  const msctf=join(wine,"dlls/msctf/msctf.c"), threadManager=join(wine,"dlls/msctf/threadmgr.c");
  writeFileSync(join(work,"wine-msctf-api.inc"),["TF_CreateThreadMgr","TF_GetThreadMgr"]
    .map(name=>wineFunction(msctf,name)).join("\n\n"));
  writeFileSync(join(work,"wine-msctf.inc"),[
    readText(msctf).split("#include")[0],
    ...readText(join(wine,"dlls/msctf/msctf_internal.h")).split("\n").filter(line=>line.startsWith("#define COOKIE_MAGIC_")),
    ...["advise_sink","free_sink","free_sinks"].map(name=>wineFunction(msctf,name)),
    ...["ThreadMgr_AddRef","ThreadMgr_Release","ThreadMgr_Activate","ThreadMgr_GetFocus","ThreadMgr_IsThreadFocus",
      "Source_QueryInterface","Source_AddRef","Source_Release","ThreadMgrSource_AdviseSink"].map(
      name=>wineFunction(threadManager,name)),
  ].join("\n\n"));

  // Keep Wine's preserved key list, but store counted UTF-16 descriptions as
  // BSTRs so GetPreservedKeyDescription can return embedded NULs too.
  const threadSource=readText(threadManager);
  const preserved=threadSource.slice(indexOf(threadSource,"typedef struct tagPreservedKey"),
    indexOf(threadSource,"} PreservedKey;")+"} PreservedKey;".length);
  const preserveKey=wineFunction(threadManager,"KeystrokeMgr_PreserveKey")
    .replace("malloc(cchDesc * sizeof(WCHAR))","SysAllocStringLen(pchDesc,cchDesc)")
    .replace("        memcpy(newkey->description, pchDesc, cchDesc*sizeof(WCHAR));","");
  writeFileSync(join(work,"wine-msctf-keys.inc"),[
    preserved,
    ...["QueryInterface","AddRef","Release","IsPreservedKey"].map(
      name=>wineFunction(threadManager,"KeystrokeMgr_"+name)),
    preserveKey,
    wineFunction(threadManager,"KeystrokeMgr_UnpreserveKey")
      .replace("free(key->description);","SysFreeString(key->description);")
  ].join("\n\n"));

  // Use Wine's class implementations, with the same module lock as our
  // thread managers. A GUID atom must remain valid across manager instances.
  function manager(name) {
    const source = readText(join(wine, "dlls/msctf", name.toLowerCase()+".c"));
    return source.split("#include")[0]+source.slice(indexOf(source, "typedef struct tag"+name))
      .replaceAll("static const ITf", "static ITf")
      .replace("free(This);", "free(This);\n    InterlockedDecrement(&objects);")
      .replace("This->refCount = 1;", "This->refCount = 1;\n    InterlockedIncrement(&objects);");
  }
  const categories = manager("CategoryMgr")
    .replace(/static HRESULT WINAPI CategoryMgr_RegisterGUID \([\s\S]*?(?=static ITfCategoryMgrVtbl)/,
      "")
    .replaceAll("swprintf(", "swprintf_s(")
    .replaceAll("StringFromGUID2(", "format_guid(")
    .replace("CLSIDFromString(", "parse_guid(")
    .replace(/RegCloseKey\((catkey|itmkey)\);/g, "if (!res) RegCloseKey($1);")
    .replace("    return hr;\n}", "    RegCloseKey(key);\n    return hr;\n}");
  writeFileSync(join(work,"wine-msctf-managers.inc"),[
    ...readText(join(wine,"libs/uuid/uuid.c")).split("\n").filter(line=>
      /^DEFINE_GUID\(CLSID_TF_(CategoryMgr|DisplayAttributeMgr),/.test(line)),
    readText(msctf).split("\n").find(line=>line.startsWith("const WCHAR szwSystemTIPKey[]")),
    wineFunction(join(wine, "dlls/combase/combase.c"), "StringFromGUID2")
      .replace("INT WINAPI StringFromGUID2", "static INT WINAPI format_guid")
      .replaceAll("CHARS_IN_GUID", "39").replace("swprintf(", "swprintf_s("),
    categories, manager("DisplayAttributeMgr"),
  ].join("\n"));

  writeCompartments(wine,work,wineFunction);
  const document = join(wine,"dlls/msctf/documentmgr.c");
  const context = join(wine,"dlls/msctf/context.c");
  const range = join(wine,"dlls/msctf/range.c");
  const doc = readText(document);
  const methods = (path,names)=>names.split(" ").map(name=>wineFunction(path,name)).join("\n");
  // The enumerator outlives the caller's reference to its document.
  const enumeration = doc.slice(indexOf(doc,"static void EnumTfContext_Destructor"))
    .replace("static const IEnumTfContextsVtbl","static IEnumTfContextsVtbl")
    .replace("free(This);","ITfDocumentMgr_Release(&This->docmgr->ITfDocumentMgr_iface);\n    free(This);")
    .replace("This->docmgr = mgr;","This->docmgr = mgr;\n    ITfDocumentMgr_AddRef(&mgr->ITfDocumentMgr_iface);");
  writeFileSync(join(work,"wine-msctf-document.inc"),[
    doc.split("#include")[0],
    doc.slice(indexOf(doc,"typedef struct tagEnumTfContext"),indexOf(doc,"static void DocumentMgr_Destructor")),
    enumeration,
    methods(document,"DocumentMgr_AddRef DocumentMgr_Release DocumentMgr_GetTop DocumentMgr_GetBase DocumentMgr_EnumContexts")
      .replaceAll("This->initialContext","NULL"),
    methods(document,"DocumentMgrSource_QueryInterface DocumentMgrSource_AddRef DocumentMgrSource_Release DocumentMgrSource_AdviseSink"),
  ].join("\n").replaceAll("impl_from_ITfSource","document_from_source"));
  writeFileSync(join(work,"wine-msctf-context.inc"),[
    readText(context).split("#include")[0],
    methods(context,"Context_AddRef Context_Release Context_GetDocumentMgr Context_GetProperty Context_GetAppProperty Context_EnumProperties Context_CreateRangeBackup"),
    methods(context,"ContextSource_QueryInterface ContextSource_AddRef ContextSource_Release"),
  ].join("\n").replaceAll("impl_from_ITfSource","context_from_source"));

  // Range anchors follow insertions/deletions, including ranges held by the
  // application across successive edit sessions.
  const ranges=readText(range);
  writeFileSync(join(work,"wine-msctf-range.inc"),[
    ranges.split("#include")[0],
    ranges.slice(indexOf(ranges,"typedef struct tagRange"),indexOf(ranges,"static HRESULT WINAPI Range_GetText"))
      .replace("LONG refCount;","LONG refCount; struct list entry;")
      .replace("ITfContext_Release(This->context);","list_remove(&This->entry); ITfContext_Release(This->context);"),
    methods(range,"Range_GetContext Range_GetFormattedText Range_GetEmbedded Range_InsertEmbedded Range_ShiftStartRegion Range_ShiftEndRegion"),
    "static ITfRangeACPVtbl rangevtbl;",
    wineFunction(range,"Range_Constructor")
      .replace("ITfContext_AddRef(This->context);","ITfContext_AddRef(This->context);\n    list_add_tail(&impl_from_ITfContext(context)->ranges,&This->entry);")
      .replace("This->anchorEnd = anchorEnd;","This->anchorEnd = anchorEnd; This->gravityEnd = TF_GRAVITY_FORWARD;"),
  ].join("\n"));
}

function writeCompartments(wine,work,wineFunction) {
  const path=join(wine,"dlls/msctf/compartmentmgr.c");
  const c=readText(path);
  const replaceMethod=(source,name,body)=>{
    const fn=wineFunction(path,name);
    return source.replace(fn,fn.slice(0,indexOf(fn,"{")+1)+"\n"+body+"\n}");
  };
  let impl=c.split("#include")[0]+c.slice(indexOf(c,"typedef struct tagCompartmentValue"));
  // Keep enumerated GUIDs valid across ClearCompartment and manager release.
  impl=impl.replace("    struct list *cursor;\n} CompartmentEnumGuid;",
      "    struct list *cursor;\n    struct list snapshot;\n    CompartmentValue copy[];\n} CompartmentEnumGuid;")
    .replace("This = calloc(1, sizeof(CompartmentEnumGuid));",
      "if (!ppOut) return E_POINTER;\n    This = calloc(1, sizeof(*This) + list_count(values) * sizeof(CompartmentValue));")
    .replace("    This->values = values;\n    This->cursor = list_head(values);",`
    CompartmentValue *item, *dst = This->copy;
    This->values = &This->snapshot;
    list_init(This->values);
    LIST_FOR_EACH_ENTRY(item, values, CompartmentValue, entry)
    {
        dst->guid = item->guid;
        list_add_tail(This->values, &dst->entry);
        ++dst;
    }
    This->cursor = list_head(This->values);`)
    .replace("new_This->cursor = This->cursor;",`struct list *p = list_head(This->values);
        while (p && p != This->cursor)
        {
            p = list_next(This->values,p);
            new_This->cursor = list_next(new_This->values,new_This->cursor);
        }`);
  impl=replaceMethod(impl,"CompartmentEnumGuid_Skip",`    CompartmentEnumGuid *This = impl_from_IEnumGUID(iface);
    while (celt && This->cursor)
    {
        This->cursor = list_next(This->values,This->cursor);
        --celt;
    }
    return celt ? S_FALSE : S_OK;`);
  // A detached ITfCompartment may outlive the manager that allocated it.
  impl=impl.replace(/ITfCompartment_Release\(value->compartment\);\s*free\(value\);/g,
      "ITfCompartment_Release(value->compartment);")
    .replace("value = malloc(sizeof(CompartmentValue));",
      "value = malloc(sizeof(CompartmentValue));\n    if (!value) return E_OUTOFMEMORY;")
    .replace("    VariantClear(&This->variant);\n    free_sinks", "    VariantClear(&This->variant);\n    free(This->valueData);\n    free_sinks")
    .replace("    LIST_FOR_EACH(cursor, &This->values)", "    if (!rguid || !ppcomp) return E_INVALIDARG;\n    *ppcomp = NULL;\n    LIST_FOR_EACH(cursor, &This->values)")
    .replace("    TRACE(\"(%p) %li %s\\n\",This,tid,debugstr_guid(rguid));", "    if (!rguid) return E_INVALIDARG;");
  impl=replaceMethod(impl,"CompartmentSource_UnadviseSink",
    "    return remove_sink(&impl_from_ITfSource(iface)->CompartmentEventSink, pdwCookie);");
  // Use the same sink snapshots and automation copies as the document path.
  impl=replaceMethod(impl,"Compartment_SetValue",`    Compartment *This = impl_from_ITfCompartment(iface);
    if (!pvarValue || (V_VT(pvarValue)!=VT_I4 && V_VT(pvarValue)!=VT_UNKNOWN && V_VT(pvarValue)!=VT_BSTR))
        return E_INVALIDARG;
    HRESULT hr=VariantCopy(&This->variant,(VARIANT *)pvarValue);
    if (FAILED(hr)) return hr;
    if (!This->valueData->owner) This->valueData->owner=tid;
    notify_compartment(&This->CompartmentEventSink,&This->valueData->guid);
    return S_OK;`);
  writeFileSync(join(work,"wine-msctf-compartments.inc"),impl
    .replace(/static const (I\w+Vtbl) /g,"static $1 ")
    .replaceAll("impl_from_ITfSource","compartment_from_source"));
}
