import {copyFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {readText,indexOf} from "../../build-tools.js";

export function prepareWininet(wine,work,wineFunction) {
  const source=join(wine,"dlls/wininet/internet.c");
  const internet=readText(source);
  const internetTypes=readText(join(wine,"dlls/wininet/internet.h"));
  const objects=indexOf(internetTypes,"    WH_HINIT = INTERNET_HANDLE_TYPE_INTERNET");
  const objectEnd=indexOf(internetTypes,"\n};",indexOf(internetTypes,"struct _object_header_t\n{"));
  writeFileSync(join(work,"wine-wininet-types.inc"),[
    internetTypes.slice(internetTypes.lastIndexOf("typedef enum",objects),objectEnd+3),
    internet.slice(indexOf(internet,"static object_header_t **handle_table;"),
        indexOf(internet,"static UINT_PTR handle_table_size;")+"static UINT_PTR handle_table_size;".length),
    ...internet.match(/^static ULONG \w*timeout = \d+;/gm),
  ].join("\n"));
  copyFileSync(join(wine,"include/wine/list.h"),join(work,"wine-list.h"));
  writeFileSync(join(work,"wine-wininet.inc"),[
    "alloc_object","WININET_AddRef","get_handle_object","invalidate_handle","WININET_Release",
    "InternetCloseHandle","set_status_callback","InternetSetStatusCallbackA","InternetSetStatusCallbackW",
    "INET_QueryOption","INET_SetOption","InternetQueryOptionA","InternetQueryOptionW","InternetReadFile",
  ].map(name=>wineFunction(source,name)).join("\n"));
}
