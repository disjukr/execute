import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export const stringExports={
  WindowsCreateString:3, WindowsCreateStringReference:4, WindowsDeleteString:1,
  WindowsDuplicateString:2, WindowsPreallocateStringBuffer:3, WindowsDeleteStringBuffer:1,
  WindowsPromoteStringBuffer:2, WindowsGetStringLen:1, WindowsGetStringRawBuffer:2,
  WindowsStringHasEmbeddedNull:2, WindowsIsStringEmpty:1, WindowsSubstring:3,
  WindowsSubstringWithSpecifiedLength:4, WindowsConcatString:3, WindowsCompareStringOrdinal:3,
  WindowsTrimStringStart:3, WindowsTrimStringEnd:3,
};

function guard(source, phrase, replacement) {
  const start=indexOf(source,phrase);
  return source.slice(0,start)+replacement+source.slice(start+phrase.length);
}
export { guard as replaceRequired };

export function writeComData(root,work,guid) {
  const strings=Object.keys(stringExports);
  const wine=readText(join(root,"dlls/combase/string.c"));
  const copy=(name)=>{
    const m=new RegExp("^\\w+ WINAPI "+name+"\\(","m").exec(wine);
    if (!m) throw new Error("Missing pinned Wine function "+name);
    const source=wine.slice(m.index,indexOf(wine,"\n}",m.index)+2);
    if (name==="WindowsConcatString")
      return guard(source,"    if (!alloc_string(priv1->header.length + priv2->header.length, out))",
        "    if (UINT32_MAX - priv1->header.length < priv2->header.length) return E_OUTOFMEMORY;\n"+
        "    if (!alloc_string(priv1->header.length + priv2->header.length, out))");
    if (name==="WindowsCompareStringOrdinal")
      return guard(source,"    *res = CompareStringOrdinal(buf1, len1, buf2, len2, FALSE) - CSTR_EQUAL;",
        "    if (len1 > INT_MAX || len2 > INT_MAX) return E_INVALIDARG;\n"+
        "    *res = CompareStringOrdinal(buf1, len1, buf2, len2, FALSE) - CSTR_EQUAL;");
    return source;
  };
  const start=indexOf(wine,"#define HSTRING_REFERENCE_FLAG");
  const prefix=guard(wine.slice(start,indexOf(wine,"/********",start)),
    "offsetof(struct hstring_private, buffer[len+1])",
    "offsetof(struct hstring_private, buffer) + ((SIZE_T)len + 1) * sizeof(WCHAR)");
  writeFileSync(join(work,"wine-winstring.inc"),wine.slice(0,indexOf(wine,"#include"))+prefix+strings.map(copy).join("\n\n"));
  const guidStart=indexOf(guid,"static inline BOOL is_valid_hex(WCHAR c)");
  const guidEnd=indexOf(guid,"\nstatic HRESULT clsid_from_string_reg",guidStart);
  writeFileSync(join(work,"wine-combase-guid.inc"),guid.slice(0,indexOf(guid,"#include"))+guid.slice(guidStart,guidEnd));
  const propvarStart=indexOf(guid,"HRESULT WINAPI FreePropVariantArray(");
  const propvarEnd=indexOf(guid,"\n}",indexOf(guid,"HRESULT WINAPI PropVariantCopy("))+2;
  const iidStart=indexOf(guid,"HRESULT WINAPI IIDFromString(");
  writeFileSync(join(work,"wine-iid.inc"),guid.slice(iidStart,indexOf(guid,"\n}",iidStart)+2));
  writeFileSync(join(work,"wine-propvariant-clear.inc"),
    guid.slice(0,indexOf(guid,"#include"))+guid.slice(propvarStart,propvarEnd));
  const streamSource=readText(join(root,"dlls/combase/hglobalstream.c"));
  let stream=streamSource.slice(indexOf(streamSource,"struct handle_wrapper\n"));
  stream=guard(stream,"GMEM_MOVEABLE | GMEM_NODISCARD | GMEM_SHARE","GMEM_MOVEABLE");
  stream=guard(stream,"    size.LowPart = stream->position.LowPart + cb;",
    "    if (cb > MAXDWORD - stream->position.LowPart) return STG_E_MEDIUMFULL;\n"+
    "    size.LowPart = stream->position.LowPart + cb;");
  writeFileSync(join(work,"wine-hglobal-stream.inc"),stream);
}
