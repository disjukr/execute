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
