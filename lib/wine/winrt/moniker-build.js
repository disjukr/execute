import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf,readText} from "../../build-tools.js";

export const monikerExports={
  GetRunningObjectTable:2,CreateItemMoniker:3,CreateAntiMoniker:1,CreateGenericComposite:3,
  ReadClassStg:2,WriteClassStg:2,ReadClassStm:2,WriteClassStm:2,
  OleLoadFromStream:3,OleSaveToStream:2,
};
export const monikerSources=["bind-context","running-objects","item-moniker","anti-moniker","composite-moniker"];

export function writeMonikers(winePath,work) {
  const bindContext = readText(join(winePath, "dlls/ole32/bindctx.c"));
  const bindStart = indexOf(bindContext, "#define  BINDCTX_FIRST_TABLE_SIZE");
  const bindEnd = indexOf(bindContext, "\n}", indexOf(bindContext, "HRESULT WINAPI CreateBindCtx(")) + 2;
  const growStart = indexOf(bindContext, "static HRESULT BindCtxImpl_ExpandTable(BindCtxImpl *This)\n", bindStart);
  const growEnd = indexOf(bindContext, "\n}", growStart) + 2;
  writeFileSync(join(work, "wine-bind-context.inc"),
    bindContext.slice(0, indexOf(bindContext, "#include")) + bindContext.slice(bindStart, growStart) +
    "#include \"bind-context-grow.h\"\n" + bindContext.slice(growEnd, bindEnd));

  const source = file => readText(join(winePath, "dlls", file));
  const license = s => s.slice(0, indexOf(s, "#include"));
  const functionText = (s, name) => {
    const start = new RegExp("^HRESULT +WINAPI " + name + "\\(", "m").exec(s).index;
    return s.slice(start, indexOf(s, "\n}", start) + 2) + "\n";
  };
  writeFileSync(join(work, "wine-moniker.h"), source("ole32/moniker.h"));
  for (const name of ["Item", "Anti", "Composite"]) {
    const s = source("ole32/" + name.toLowerCase() + "moniker.c");
    let impl = license(s) + s.slice(indexOf(s, "typedef struct " + name + "MonikerImpl"));
    // These monikers live in the calling guest. Do not advertise the RPC marshaler.
    const start = indexOf(impl, "    else if (IsEqualIID(&IID_IMarshal, riid))");
    if (name === "Composite") {
      impl = impl.slice(0, start) + impl.slice(indexOf(impl, "    /* Check that", start));
      impl = impl.slice(0, indexOf(impl, "static HRESULT WINAPI CompositeMonikerMarshalImpl_QueryInterface")) +
        impl.slice(indexOf(impl, "static HRESULT WINAPI\nEnumMonikerImpl_QueryInterface"));
      impl = impl.slice(0, indexOf(impl, "static const IMarshalVtbl VT_MarshalImpl")) +
        impl.slice(indexOf(impl, "struct comp_node\n"));
      impl = impl.replace("    object->IMarshal_iface.lpVtbl = &VT_MarshalImpl;", "");
    } else {
      impl = impl.slice(0, start) + impl.slice(indexOf(impl, "\n    }\n", start) + 7);
    }
    if (name === "Item") {
      // Validate the ANSI terminator before accessing it. Wine's loader
      // already understands records carrying an optional Unicode tail.
      impl = impl.replace("if (buffer[i])", "if (i == str_len)")
        .replace("if (str_len % sizeof(WCHAR))", "if (str_len > MAXDWORD - sizeof(WCHAR) || str_len % sizeof(WCHAR))");
      impl = impl.slice(0, indexOf(impl, "static HRESULT WINAPI ItemMonikerImpl_Save(")) +
        '#include "item-save.h"\n' + impl.slice(indexOf(impl, "static HRESULT WINAPI ItemMonikerImpl_GetSizeMax("));
    }
    writeFileSync(join(work, "wine-" + name.toLowerCase() + "-moniker.inc"), impl);
  }

  const rot = source("ole32/moniker.c");
  const end = indexOf(rot, "\n}", indexOf(rot, "static ULONG WINAPI RunningObjectTableImpl_Release")) + 2;
  writeFileSync(join(work, "wine-rot.inc"), license(rot) +
    rot.slice(indexOf(rot, "static HRESULT get_moniker_comparison_data("), end)
      .replace("if (hr != S_OK)", "if (hr == S_OK && size > ROT_COMPARE_MAX) hr = E_INVALIDARG;\n        if (hr != S_OK)") + "\n");
  const storage = source("coml2/storage32.c"), ole = source("ole32/storage32.c");
  writeFileSync(join(work, "wine-class-storage.inc"), license(storage) +
    ["WriteClassStg", "ReadClassStg", "WriteClassStm", "ReadClassStm"].map(name => functionText(storage,name)).join("") +
    license(ole) + functionText(ole, "OleSaveToStream") +
    functionText(ole, "OleLoadFromStream")
      .replace("res=ReadClassStm(", "if (!ppvObj) return E_POINTER;\n    *ppvObj = NULL;\n    res=ReadClassStm(")
      .replace("res=CoCreateInstance(", "res=activate_persisted_object(")
      .replace("IUnknown_Release((IUnknown*)*ppvObj);", "IUnknown_Release((IUnknown*)*ppvObj); *ppvObj = NULL;")
      .replace("IPersistStream_Release(xstm);",
        "IPersistStream_Release(xstm);\n    if (FAILED(res)) { IUnknown_Release((IUnknown*)*ppvObj); *ppvObj = NULL; }"));
}
