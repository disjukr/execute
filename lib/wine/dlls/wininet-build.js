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
    "InternetWriteFile","InternetQueryDataAvailable",
  ].map(name=>wineFunction(source,name)).join("\n"));
  const header=join(wine,"dlls/wininet/internet.h");
  const http=readText(join(wine,"dlls/wininet/http.c"));
  const type=indexOf(internetTypes,"#define HDR_ISREQUEST");
  writeFileSync(join(work,"wine-wininet-headers.inc"),
    internetTypes.slice(type,indexOf(internetTypes,"*LPHTTPHEADERW;",type)+"*LPHTTPHEADERW;".length));
  // http.c declares its static helpers before their definitions.
  function definition(name) {
    const start=new RegExp("^\\w[\\w *]+\\b"+name+"\\([^;{}]*\\)\\s*\\{","m").exec(http);
    if (!start) throw Error("Missing WinINet HTTP function "+name);
    return http.slice(start.index,indexOf(http,"\n}",start.index)+2);
  }
  writeFileSync(join(work,"wine-wininet-request.inc"),[
    http.match(/^#define HTTP_ADDHDR_FLAG_REQ.*$/m)[0],
    http.match(/^#define COALESCEFLAGS.*$/m)[0],
    ...["HTTP_FreeTokens","strip_spaces","HTTP_InterpretHttpHeader","HTTP_InsertCustomHeader",
      "HTTP_DeleteCustomHeader","HTTP_GetCustomHeaderIndex","HTTP_ProcessHeader"].map(definition),
    definition("HTTP_HttpAddRequestHeadersW").replace("lstrcpynW( buffer,",
      "if (!buffer) return ERROR_OUTOFMEMORY;\n    lstrcpynW( buffer,"),
    definition("HttpAddRequestHeadersW"),
  ].join("\n"));
  const schemes=indexOf(internet,"static const WCHAR *url_schemes[]");
  writeFileSync(join(work,"wine-wininet-url.inc"),[
    internet.slice(schemes,indexOf(internet,"\n};",schemes)+3),
    wineFunction(header,"strndupW"),wineFunction(header,"strndupAtoW"),
    ...["GetInternetSchemeW","set_url_component","set_url_component_AtoW","set_url_component_WtoA",
      "convert_url_canonicalization_flags","InternetCanonicalizeUrlW",
      "InternetCrackUrlA"].map(name=>wineFunction(source,name)),
    wineFunction(source,"InternetCrackUrlW")
      .replace("PathCreateFromUrlW(lpszUrl, tmppath, &len, 0);",
        "if (FAILED(PathCreateFromUrlW(lpszUrl, tmppath, &len, 0))) { SetLastError(ERROR_INTERNET_INVALID_URL); return FALSE; }")
      .replace("memcpy(tmppath, lpszcp, len * sizeof(WCHAR));",
        "if (len >= ARRAY_SIZE(tmppath)) { SetLastError(ERROR_INTERNET_INVALID_URL); return FALSE; }\n                memcpy(tmppath, lpszcp, len * sizeof(WCHAR));"),
  ].join("\n"));
}
