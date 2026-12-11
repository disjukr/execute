import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function writeCompoundStorage(wine, work) {
  const path = join(wine, "dlls/ole32");
  const storage = readText(join(path, "storage32.c"));
  let direct = storage.slice(0, indexOf(storage, "static HRESULT create_storagefile("));
  function replace(from, to) {
    const start = indexOf(direct, from);
    direct = direct.slice(0, start) + to + direct.slice(start + from.length);
  }
  function removeBlock(begin, next) {
    const start = indexOf(direct, begin);
    direct = direct.slice(0, start) + direct.slice(indexOf(direct, next, start));
  }
  removeBlock("static DirRef TransactedSnapshotImpl_FindFreeEntry(", "void StorageUtl_ReadWord(");
  replace("static HRESULT Storage_ConstructTransacted(StorageBaseImpl*,BOOL,StorageBaseImpl**);\n", "");
  replace("  StorageBaseImpl*       newTransactedStorage;\n", "");
  removeBlock("      if (grfMode & STGM_TRANSACTED)\n      {\n        res = Storage_ConstructTransacted",
    "      list_add_tail(&This->storageHead");
  replace("      list_add_tail(&This->storageHead", "      *ppstg = &newStorage->base.IStorage_iface;\n\n      list_add_tail(&This->storageHead");
  replace("  if (stgm&~STGM_KNOWN_FLAGS)", "  if (stgm & (STGM_TRANSACTED | STGM_DIRECT_SWMR))\n    return E_FAIL;\n\n  if (stgm&~STGM_KNOWN_FLAGS)");
  replace("extern const IPropertySetStorageVtbl IPropertySetStorage_Vtbl;\n", "");
  replace("  This->base.IPropertySetStorage_iface.lpVtbl = &IPropertySetStorage_Vtbl;\n", "");
  replace("    newStorage->base.IPropertySetStorage_iface.lpVtbl = &IPropertySetStorage_Vtbl;\n", "");
  removeBlock("  else if (IsEqualGUID(&IID_IPropertySetStorage, riid))", "  /* locking interface is reported for writer only */");
  removeBlock("  if (hFile)\n    hr = FileLockBytesImpl_Construct", "  if (SUCCEEDED(hr))\n    hr = ILockBytes_Stat");
  replace("  if (SUCCEEDED(hr))\n    hr = ILockBytes_Stat", "  This->lockBytes = pLkbyt;\n  ILockBytes_AddRef(pLkbyt);\n\n  if (SUCCEEDED(hr))\n    hr = ILockBytes_Stat");
  const start = indexOf(storage, "HRESULT WINAPI StgCreateDocfileOnILockBytes(");
  const end = indexOf(storage, "\n}", start) + 2;
  direct += storage.slice(start, end);
  replace("  StorageBaseImpl* newStorage = 0;", "  StorageImpl* newStorage = 0;");
  replace("  hr = Storage_Construct(\n", "  hr = StorageImpl_Construct(\n");
  replace("  *ppstgOpen = &newStorage->IStorage_iface;", "  *ppstgOpen = &newStorage->base.IStorage_iface;");
  const noDebug = body => body.replace('#include "wine/debug.h"', "");
  writeFileSync(join(work, "wine-ole32-storage.inc"), noDebug(direct)
    .replace('#include "wine/wingdi16.h"', "")
    .replace('#include "compobj_private.h"', "")
    .replace("#include <assert.h>", ""));
  writeFileSync(join(work, "wine-ole32-storage-stream.inc"), noDebug(readText(join(path, "stg_stream.c"))));
  const crt = [
    ["string.c", ["memcpy", "memcmp", "memset_aligned_32", "memset"]],
    ["wcstring.c", ["wcslen", "wcscpy", "wcscmp"]],
  ].flatMap(([file, names]) => {
    const text = readText(join(wine, "dlls/ntdll", file));
    return names.map(name => {
      const start = new RegExp("^[A-Za-z_][\\w *]+\\b" + name + "\\(", "m").exec(text);
      if (!start) throw Error("Missing Wine storage dependency " + name);
      return text.slice(start.index, indexOf(text, "\n}", start.index) + 2);
    });
  });
  writeFileSync(join(work, "wine-ole32-storage-crt.inc"), crt.join("\n\n"));
}

export function writeOleConversion(wine, work) {
  const storage = readText(join(wine, "dlls/ole32/storage32.c"));
  function source(start, finish) {
    const from = indexOf(storage, start);
    return storage.slice(from, indexOf(storage, finish, from) + finish.length);
  }
  const metadata = source("#define OLESTREAM_ID ", "} OLECONVERT_OLESTREAM_DATA;");
  const presentation = source("/* Ole Presentation Stream structure */", "} OLECONVERT_ISTORAGE_OLEPRES;");
  // OLESTREAM is callback-provided, so validate the two sizes Wine uses
  // for its fixed arrays and unsigned presentation-header subtraction.
  const load = source("static HRESULT OLECONVERT_LoadOLE10(", "\n}")
    .replace("if(pData->dwOleTypeNameLength > 0)", `if (pData->dwOleTypeNameLength > sizeof(pData->strOleTypeName))
                    return CONVERT10_E_OLESTREAM_FMT;
                if(pData->dwOleTypeNameLength > 0)`)
    .replace("pData->dwDataLength -= 8;", `if (pData->dwDataLength < sizeof(pData->strUnknown))
                        return CONVERT10_E_OLESTREAM_FMT;
                    pData->dwDataLength -= sizeof(pData->strUnknown);`);
  const ole = source("HRESULT STORAGE_CreateOleStream(IStorage *storage, DWORD flags)\n{", "\n}");
  const save = source("static void OLECONVERT_CreateOlePresStream(", "\n}")
    .replace("static void", "static HRESULT")
    .replaceAll("hRes = IStream_Write", "if (SUCCEEDED(hRes)) hRes = IStream_Write")
    .replace(/\n}$/, "\n    return hRes;\n}");
  writeFileSync(join(work, "wine-ole32-convert.inc"), [metadata, presentation, load, ole, save].join("\n\n"));
}
