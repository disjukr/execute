import {writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {readText,indexOf} from "../../build-tools.js";
import {stringCollection} from "./application-languages-build.js";

export function writeStringVector(work) {
  const wine=resolve(import.meta.dirname,"../../../vendor/wine");
  const collections=readText(join(wine,"include/windows.foundation.collections.idl"));
  const source=readText(join(wine,"dlls/windows.media.speech/vector.c"));
  const header=readText(join(wine,"dlls/windows.media.speech/private.h"));
  const body=source.slice(indexOf(source,"struct iterator_hstring\n"),indexOf(source,"HRESULT vector_hstring_create_copy"))
    .replace("HSTRING tmp, *tmp2 = impl->elements;", "HSTRING tmp, *tmp2 = impl->elements;\n    if (index > impl->size) return E_BOUNDS;")
    .replaceAll("if (start_index >= impl->size) return E_BOUNDS;", "if (start_index > impl->size) return E_BOUNDS;")
    .replace("impl->capacity = max(32, impl->capacity * 3 / 2);",
      "unsigned capacity = max(32, impl->capacity * 3 / 2);")
    .replace("realloc(impl->elements, impl->capacity *","realloc(impl->elements, capacity *")
    .replace("    }\n\n    memmove(impl->elements + index + 1","        impl->capacity = capacity;\n    }\n\n    memmove(impl->elements + index + 1")
    .replaceAll("impl->elements[i] == element","equal_string(impl->elements[i], element)")
    .replace("    return IVectorView_HSTRING_GetMany(impl->view, impl->index, items_size, items, count);",
      "    HRESULT hr = IVectorView_HSTRING_GetMany(impl->view, impl->index, items_size, items, count);\n    if (SUCCEEDED(hr)) impl->index += *count;\n    return hr;");
  writeFileSync(join(work,"wine-vector.inc"),[
    source.slice(0,indexOf(source,"#include")),
    ...["IIterator","IIterable","IVectorView","IVector"].map(name=>stringCollection(collections,name)),
    header.slice(indexOf(header,"#define DEFINE_IINSPECTABLE_("),indexOf(header,"#define DEFINE_IINSPECTABLE_OUTER(")),
    body,
  ].join("\n"));
}
