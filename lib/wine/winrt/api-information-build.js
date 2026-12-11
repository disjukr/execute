import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { indexOf, readText } from "../../build-tools.js";
import { declareInspectableInterface } from "./property-value-build.js";

export function writeApiInformation(work) {
  const wine = resolve(import.meta.dirname,"../../../vendor/wine");
  const idl = readText(join(wine,"include/windows.foundation.metadata.idl"));
  const source = readText(join(wine,"dlls/wintypes/main.c"));
  const macros = readText(join(wine,"dlls/wintypes/private.h"));
  const section = (text,start,end) => text.slice(indexOf(text,start),indexOf(text,end));
  writeFileSync(join(work,"wine-api-information.inc"),[
    source.slice(0,indexOf(source,"#include")),
    declareInspectableInterface(idl,"IApiInformationStatics"),
    section(source,"static const struct\n{\n    const WCHAR *name;\n    unsigned int max_major;","struct api_information_statics\n")
      .replace("ARRAY_SIZE(present_contracts)", "ARRAYSIZE(present_contracts)")
      .replace("!wcsicmp( name, present_contracts[i].name )",
        "CompareStringOrdinal(name,-1,present_contracts[i].name,-1,TRUE) == CSTR_EQUAL"),
    section(macros,"#define DEFINE_IINSPECTABLE_(","#define DEFINE_IINSPECTABLE_OUTER("),
    section(source,"struct api_information_statics\n","static HRESULT STDMETHODCALLTYPE api_information_statics_factory_GetIids(")
      .replace("    TRACE(\"iface %p, iid %s, out %p.\\n\", iface, debugstr_guid(iid), out);",
        "    if (!out) return E_POINTER;\n    if (!iid) { *out = NULL; return E_INVALIDARG; }"),
    '#include "api-information-factory.h"',
    section(source,"static const struct IActivationFactoryVtbl api_information_statics_factory_vtbl",
      "static HRESULT STDMETHODCALLTYPE api_information_statics_IsTypePresent("),
    '#include "api-information-members.h"',
    section(source,"static const struct IApiInformationStaticsVtbl api_information_statics_vtbl",
      "struct property_value_statics\n"),
  ].join("\n"));
}
