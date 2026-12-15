import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { readText, indexOf } from "../../build-tools.js";

export function writeMsctf(wine, work, wineFunction) {
  writeFileSync(join(work,"wine-msctf-list.h"),readText(join(wine,"include/wine/list.h")));
  const msctf=join(wine,"dlls/msctf/msctf.c"), threadManager=join(wine,"dlls/msctf/threadmgr.c");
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
}
