import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function writeErrorInfo(wine, work) {
  const errorSource=readText(join(wine,"dlls/combase/errorinfo.c"));
  const errorStart=indexOf(errorSource,"struct error_info\n");
  const errorEnd=indexOf(errorSource,"\n}",indexOf(errorSource,"HRESULT WINAPI CreateErrorInfo("))+2;
  const errorBody=errorSource.slice(errorStart,errorEnd);
  writeFileSync(join(work,"wine-errorinfo.inc"),
    errorSource.slice(0,indexOf(errorSource,"#define COBJMACROS"))+errorBody+"\n");
}
