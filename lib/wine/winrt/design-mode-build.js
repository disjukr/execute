import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { indexOf, readText } from "../../build-tools.js";
import { declareInspectableInterface } from "./property-value-build.js";

export function writeDesignMode(work) {
  const wine = resolve(import.meta.dirname, "../../../vendor/wine");
  const source = readText(join(wine, "dlls/windows.applicationmodel/designmode.c"));
  const idl = readText(join(wine, "include/windows.applicationmodel.idl"));
  const code = source.slice(indexOf(source, "struct design_mode_statics\n"),
    indexOf(source, "IActivationFactory *design_mode_factory ="));
  const factory = code.replaceAll(/\bactivation_factory_(\w+)/g, "design_mode_factory_$1")
    .replaceAll("impl_from_IActivationFactory", "design_mode_from_factory")
    .replaceAll(/(I\w+)_AddRef\(\*out\);/g, "$1_AddRef(($1 *)*out);")
    .replace("    if (IsEqualGUID(iid, &IID_IUnknown)", "    if (!out) return E_POINTER;\n    if (IsEqualGUID(iid, &IID_IUnknown)")
    .replace(/    FIXME\("iface %p, iid_count .*\n    return E_NOTIMPL;/,
      "    if (!iid_count || !iids) return E_POINTER;\n" +
      "    *iid_count = 0;\n    *iids = CoTaskMemAlloc(2 * sizeof(**iids));\n    if (!*iids) return E_OUTOFMEMORY;\n" +
      "    (*iids)[0] = IID_IDesignModeStatics;\n    (*iids)[1] = IID_IDesignModeStatics2;\n    *iid_count = 2;\n    return S_OK;")
    .replace(/    FIXME\("iface %p, class_name .*\n    return E_NOTIMPL;/,
      "    return WindowsCreateString(design_mode_name, ARRAYSIZE(design_mode_name) - 1, class_name);")
    .replace(/    FIXME\("iface %p, trust_level .*\n    return E_NOTIMPL;/,
      "    if (!trust_level) return E_POINTER;\n    *trust_level = BaseTrust;\n    return S_OK;")
    .replace(/    FIXME\("iface %p, instance .*/,
      "    if (!instance) return E_POINTER;\n    *instance = NULL;")
    .replaceAll(/    FIXME\("iface %p, value .*\n\n    return E_NOTIMPL;/g,
      "    /* Execute runs applications without a XAML design host. */\n" +
      "    if (!value) return E_POINTER;\n    *value = FALSE;\n    return S_OK;");
  writeFileSync(join(work, "wine-design-mode.inc"), [
    source.slice(0, indexOf(source, "#include")),
    'static const WCHAR design_mode_name[] = L"Windows.ApplicationModel.DesignMode";',
    declareInspectableInterface(idl, "IDesignModeStatics"),
    declareInspectableInterface(idl, "IDesignModeStatics2"),
    factory,
  ].join("\n"));
}
