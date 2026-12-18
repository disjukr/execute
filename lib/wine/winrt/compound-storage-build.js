import { replaceRequired as guard } from "./com-data-build.js";
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function writeCompoundStorage(wine, work) {
  let lockbytes=readText(join(wine,"dlls/coml2/memlockbytes.c"));
  const lockbytesCode=indexOf(lockbytes,"struct HGLOBALLockBytesImpl\n");
  lockbytes=lockbytes.slice(0,indexOf(lockbytes,"#include"))+lockbytes.slice(lockbytesCode);
  lockbytes=guard(lockbytes,"  lockbytes = HeapAlloc", "  if (!ret) return E_INVALIDARG;\n  *ret = NULL;\n  lockbytes = HeapAlloc");
  // The guest's movable HGLOBALs cannot be discarded without a caller resize.
  lockbytes=guard(lockbytes,"GMEM_MOVEABLE | GMEM_NODISCARD","GMEM_MOVEABLE");
  lockbytes=guard(lockbytes,"  /*\n   * Initialize the size of the array",
    "  if (!lockbytes->supportHandle)\n  {\n    HeapFree(GetProcessHeap(), 0, lockbytes);\n    return E_OUTOFMEMORY;\n  }\n\n" +
    "  /*\n   * Initialize the size of the array");
  lockbytes=guard(lockbytes,"  if (ulOffset.LowPart > This->byteArraySize.LowPart)",
    "  *pcbRead = 0;\n  if (ulOffset.HighPart || ulOffset.LowPart > This->byteArraySize.LowPart)");
  lockbytes=guard(lockbytes,"  supportBuffer = GlobalLock(This->supportHandle);\n\n  memcpy(pv,",
    "  if (!bytesToReadFromBuffer) return cb ? STG_E_READFAULT : S_OK;\n" +
    "  supportBuffer = GlobalLock(This->supportHandle);\n  if (!supportBuffer) return STG_E_READFAULT;\n\n  memcpy(pv,");
  lockbytes=guard(lockbytes,"  if (cb == 0)","  *pcbWritten = 0;\n  if (ulOffset.HighPart || cb > MAXDWORD - ulOffset.LowPart) return STG_E_MEDIUMFULL;\n  if (cb == 0)");
  lockbytes=guard(lockbytes,"  supportBuffer = GlobalLock(This->supportHandle);\n\n  memcpy((char *)",
    "  supportBuffer = GlobalLock(This->supportHandle);\n  if (!supportBuffer) return STG_E_WRITEFAULT;\n\n  memcpy((char *)");
  writeFileSync(join(work,"wine-lockbytes.inc"),lockbytes);

  const path = join(wine, "dlls/ole32");
  const storage = readText(join(path, "storage32.c"));
  // Retain Wine's shared direct and transacted storage implementation.
  // Both the file and memory backends implement ILockBytes in the guest.
  let direct = storage.slice(0, indexOf(storage, "HRESULT WINAPI StgSetTimes("));
  const coml2 = readText(join(wine, "dlls/coml2/storage32.c"));
  for (const name of ["StgIsStorageFile", "StgIsStorageILockBytes"]) {
    const start = indexOf(coml2, "HRESULT WINAPI " + name + "(");
    direct += coml2.slice(start, indexOf(coml2, "\n}", start) + 2) + "\n";
  }
  function replace(from, to) {
    const start = indexOf(direct, from);
    direct = direct.slice(0, start) + to + direct.slice(start + from.length);
  }
  function removeBlock(begin, next) {
    const start = indexOf(direct, begin);
    direct = direct.slice(0, start) + direct.slice(indexOf(direct, next, start));
  }
  replace("extern const IPropertySetStorageVtbl IPropertySetStorage_Vtbl;\n", "");
  replace("  This->base.IPropertySetStorage_iface.lpVtbl = &IPropertySetStorage_Vtbl;\n", "");
  replace("    newStorage->base.IPropertySetStorage_iface.lpVtbl = &IPropertySetStorage_Vtbl;\n", "");
  removeBlock("  else if (IsEqualGUID(&IID_IPropertySetStorage, riid))", "  /* locking interface is reported for writer only */");
  // Wine copies a shared transacted file into its own temporary storage
  // under the commit lock. Scope read-ahead strictly to that copy.
  const lock = "  hr = StorageImpl_LockRegionSync(This, offset, cb, LOCK_ONLYONCE, NULL);";
  replace(lock, lock+"\n  if (!write && SUCCEEDED(hr) && (This->locks_supported & LOCK_ONLYONCE))\n"+
    "    storage_file_snapshot(This->lockBytes, TRUE);");
  const unlock = "  hr = StorageImpl_UnlockRegion(This, offset, cb, LOCK_ONLYONCE);";
  replace(unlock, "  if (!write) storage_file_snapshot(This->lockBytes, FALSE);\n"+unlock);
  // Priority readers hold a byte in the second priority range until
  // destruction. A transacted writer must lock the entire range to commit.
  const priority = "            hr = StorageImpl_LockOne(This, RANGELOCK_PRIORITY2_FIRST, RANGELOCK_PRIORITY2_LAST);";
  replace(priority,priority+"\n        if (SUCCEEDED(hr)) storage_file_snapshot(This->lockBytes, TRUE);");
  const release = "  for (i = 0; i < ARRAY_SIZE(This->locked_bytes); i++)\n  {\n    ULARGE_INTEGER offset, cb;";
  replace(release,"  if (This->lockBytes && (This->base.openFlags & STGM_PRIORITY))\n"+
    "    storage_file_snapshot(This->lockBytes, FALSE);\n"+release);
  // Anonymous scratch storage has no public file name. Keep those sectors
  // on the same Wine HGLOBAL backend instead of making a host file for
  // every intermediate transaction.
  replace("  if (pwcsName == 0)\n  {\n    WCHAR tempPath[MAX_PATH];",
    '#include "compound-scratch.h"\n  if (pwcsName == 0)\n  {\n    WCHAR tempPath[MAX_PATH];');
  const noDebug = body => body.replace('#include "wine/debug.h"', "");
  writeFileSync(join(work, "wine-ole32-storage.inc"), noDebug(direct)
    .replace('#include "wine/wingdi16.h"', "")
    .replace('#include "compobj_private.h"', "")
    .replace("#include <assert.h>", ""));
  let file = noDebug(readText(join(path, "filelockbytes.c")));
  file = guard(file,"    HANDLE hfile;", "    HANDLE hfile;\n    struct storage_window *window;");
  file = guard(file,"  This->hfile = hFile;", "  This->window = NULL;\n  This->hfile = hFile;");
  file = guard(file,"        CloseHandle(This->hfile);",
    "        storage_file_snapshot(iface, FALSE);\n        CloseHandle(This->hfile);");
  file = guard(file,"static HRESULT WINAPI FileLockBytesImpl_ReadAt(",
    '#include "compound-window.h"\nstatic HRESULT WINAPI FileLockBytesImpl_ReadAt(');
  file = guard(file,"    offset.QuadPart = ulOffset.QuadPart;",
    "    if (This->window && storage_read_window(This, ulOffset.QuadPart, pv, cb, pcbRead)) return S_OK;\n"+
    "    offset.QuadPart = ulOffset.QuadPart;");
  writeFileSync(join(work, "wine-ole32-filelockbytes.inc"), file
    .replace("if (!GetFullPathNameW(pwcsName, MAX_PATH, fullpath, NULL))",
      "DWORD n = GetFullPathNameW(pwcsName, MAX_PATH, fullpath, NULL);\n    if (!n || n >= MAX_PATH)")
    .replace("        lstrcpyW(pstatstg->pwcsName, This->pwcsName);",
      "        if (!pstatstg->pwcsName) return E_OUTOFMEMORY;\n        lstrcpyW(pstatstg->pwcsName, This->pwcsName);"));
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
