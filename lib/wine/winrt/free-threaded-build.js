import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf} from "../../build-tools.js";

export function writeFreeThreadedMarshaler(marshal,work) {
  const streamStart=indexOf(marshal,"HRESULT WINAPI CoGetInterfaceAndReleaseStream(");
  const streamEnd=indexOf(marshal,"\n}",indexOf(marshal,"HRESULT WINAPI CoMarshalInterThreadInterfaceInStream("))+2;
  writeFileSync(join(work,"wine-marshal-stream.inc"),marshal.slice(0,indexOf(marshal,"#include"))+
    marshal.slice(streamStart,streamEnd).replace("memset(&seekto, 0, sizeof(seekto));","seekto.QuadPart = 0;"));
  const ftTypes=indexOf(marshal,"struct ftmarshaler\n");
  const ftTypesEnd=indexOf(marshal,"/*******",ftTypes);
  const ftMethods=indexOf(marshal,"static HRESULT WINAPI ftmarshaler_inner_QueryInterface(");
  const ftEnd=indexOf(marshal,"\n}",indexOf(marshal,"HRESULT WINAPI CoCreateFreeThreadedMarshaler("))+2;
  let ft=marshal.slice(ftMethods,ftEnd);
  for (const [name,body] of [
    ["ftmarshaler_MarshalInterface","return ft_marshal_payload(stream,riid,pv,dest_context,mshlflags);"],
    ["ftmarshaler_UnmarshalInterface","return ft_read_payload(stream,riid,ppv,FALSE);"],
    ["ftmarshaler_ReleaseMarshalData","return ft_read_payload(stream,NULL,NULL,TRUE);"],
  ]) {
    const begin=indexOf(ft,"\n{",indexOf(ft,"WINAPI "+name+"("));
    const end=indexOf(ft,"\n}",begin)+2;
    ft=ft.slice(0,begin)+"\n{\n    "+body+"\n}"+ft.slice(end);
  }
  ft=ft
    .replace(/    IMarshal \*marshal = NULL;\n    HRESULT hr;\n/g,"")
    .replace(/    \/\* Use the standard marshal[l]?er to handle all other cases \*\/\n[^}]+returns? hr;/g,
      "    return E_NOTIMPL;")
    .replace("        *size = sizeof(mshlflags)", "        if (mshlflags & ~(MSHLFLAGS_TABLESTRONG | MSHLFLAGS_NOPING)) return E_NOTIMPL;\n        *size = sizeof(mshlflags)")
    .replace("    object = malloc(sizeof(*object));", "    if (!marshaler) return E_INVALIDARG;\n    *marshaler = NULL;\n    object = malloc(sizeof(*object));");
  if (ft.includes("CoGetStandardMarshal(")) throw new Error("Unexpected Wine free-threaded marshal fallback");
  writeFileSync(join(work,"wine-free-threaded-marshaler.inc"),
    marshal.slice(0,indexOf(marshal,"#include"))+marshal.slice(ftTypes,ftTypesEnd)+ft);
}
