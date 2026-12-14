import {writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {readText,indexOf} from "../../build-tools.js";
import {collectionInterface,stringCollection} from "./application-languages-build.js";

export function writeVectors(work) {
  const wine=resolve(import.meta.dirname,"../../../vendor/wine");
  const collections=readText(join(wine,"include/windows.foundation.collections.idl"));
  const source=readText(join(wine,"dlls/windows.media.speech/vector.c"));
  const header=readText(join(wine,"dlls/windows.media.speech/private.h"));
  function checkedVector(code,type) {
    return code
      .replaceAll("if (start_index >= impl->size) return E_BOUNDS;", "if (start_index > impl->size) return E_BOUNDS;")
      .replace("impl->capacity = max(32, impl->capacity * 3 / 2);",
        "unsigned capacity = max(32, impl->capacity * 3 / 2);")
      .replace("realloc(impl->elements, impl->capacity *","realloc(impl->elements, capacity *")
      .replace("    }\n\n    memmove(impl->elements + index + 1","        impl->capacity = capacity;\n    }\n\n    memmove(impl->elements + index + 1")
      .replace(`    return IVectorView_${type}_GetMany(impl->view, impl->index, items_size, items, count);`,
        `    HRESULT hr = IVectorView_${type}_GetMany(impl->view, impl->index, items_size, items, count);\n    if (SUCCEEDED(hr)) impl->index += *count;\n    return hr;`);
  }
  const body=source.slice(indexOf(source,"struct iterator_hstring\n"),indexOf(source,"HRESULT vector_hstring_create_copy"))
    .replace("HSTRING tmp, *tmp2 = impl->elements;", "HSTRING tmp, *tmp2 = impl->elements;\n    if (index > impl->size) return E_BOUNDS;")
    .replaceAll("impl->elements[i] == element","equal_string(impl->elements[i], element)");
  // XAML supplies per-element IIDs by value. Views and iterators must retain
  // these after both the caller's stack frame and the original vector are gone.
  const objects=source.slice(indexOf(source,"struct iterator_inspectable\n"))
    .replace("const GUID *iid;", "GUID iid;")
    .replace("iid, impl->iid)", "iid, &impl->iid)")
    .replaceAll("iid, impl->iids.", "iid, &impl->iids.")
    .replace("QueryInterface(view, impl->iids.", "QueryInterface(view, &impl->iids.")
    .replace("IInspectable **tmp = impl->elements;", "IInspectable **tmp = impl->elements;\n    if (index > impl->size) return E_BOUNDS;")
    .replace("    IInspectable_Release(impl->elements[index]);\n    IInspectable_AddRef((impl->elements[index] = value));",
      "    IInspectable *previous = impl->elements[index];\n    IInspectable_AddRef((impl->elements[index] = value));\n    IInspectable_Release(previous);");
  writeFileSync(join(work,"wine-vector.inc"),[
    source.slice(0,indexOf(source,"#include")),
    ...["IIterator","IIterable","IVectorView","IVector"].map(name=>stringCollection(collections,name)),
    header.slice(indexOf(header,"#define DEFINE_IINSPECTABLE_("),indexOf(header,"#define DEFINE_IINSPECTABLE_OUTER(")),
    checkedVector(body,"HSTRING"),
    ...["IIterator","IIterable","IVectorView","IVector"].map(name=>
      collectionInterface(collections,name,"IInspectable","IInspectable *","cinterface(IInspectable)")),
    "struct vector_iids { GUID iterable, iterator, vector, view; };",
    checkedVector(objects,"IInspectable"),
  ].join("\n"));
}
