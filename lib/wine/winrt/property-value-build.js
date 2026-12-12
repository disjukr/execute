import { createHash } from "node:crypto";
import { writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

// WinRT parameterized interface IDs are UUIDv5 hashes of the type signature.
export function parameterizedId(generic, signature) {
  const namespace = Buffer.from("11f47ad57b7342c0abae878b1e16adee", "hex");
  const name = `pinterface({${generic}};${signature})`;
  const bytes = createHash("sha1").update(namespace).update(name).digest();
  bytes[6] = (bytes[6] & 15) | 0x50;
  bytes[8] = (bytes[8] & 63) | 0x80;
  return bytes.subarray(0,16).toString("hex");
}

function declareInterface(type, id, methods) {
  const hex = id.replaceAll("-", "");
  const tail = hex.slice(16).match(/../g).map(byte => "0x" + byte);
  return `#define ${type}_AddRef(self) ((self)->lpVtbl->AddRef(self))
static const IID IID_${type}={0x${hex.slice(0,8)},0x${hex.slice(8,12)},0x${hex.slice(12,16)},{${tail}}};
typedef struct ${type} { const struct ${type}Vtbl *lpVtbl; } ${type};
struct ${type}Vtbl {
    HRESULT (WINAPI *QueryInterface)(${type} *,REFIID,void **);
    ULONG (WINAPI *AddRef)(${type} *);
    ULONG (WINAPI *Release)(${type} *);
    HRESULT (WINAPI *GetIids)(${type} *,ULONG *,IID **);
    HRESULT (WINAPI *GetRuntimeClassName)(${type} *,HSTRING *);
    HRESULT (WINAPI *GetTrustLevel)(${type} *,TrustLevel *);
    ${methods}
};`;
}

export function declareInspectableInterface(idl, type) {
  const start = indexOf(idl,`interface ${type} : IInspectable`);
  const id = idl.slice(idl.lastIndexOf("uuid(",start)+5,start).split(")")[0];
  const body = idl.slice(start,indexOf(idl,"}",start));
  const methods = Array.from(body.matchAll(/(?:\[overload\("[^"]+"\)\] )?(?:\[prop(get|put)\] )?HRESULT (\w+)\(([^;]*)\);/g),
    ([,accessor,name,args]) => {
      const params = args.replace(/\[[^\]]+\]\s*|Windows\.Foundation\./g,"");
      return `HRESULT (WINAPI *${accessor ? accessor+"_" : ""}${name})(${type} *${params ? ","+params : ""});`;
    });
  return declareInterface(type,id,methods.join("\n    "));
}

export function writePropertyValue(work) {
  const root = resolve(import.meta.dirname,"../../../vendor/wine");
  const idl = readText(join(root,"include/windows.foundation.idl"));
  const wine = readText(join(root,"dlls/wintypes/main.c"));
  const macros = readText(join(root,"dlls/wintypes/private.h"));
  const types = idl.slice(indexOf(idl,"enum PropertyType\n"),indexOf(idl,"struct Point\n"));
  const declarations = [`typedef enum PropertyType {
    ${Array.from(types.matchAll(/(\w+)\s*=\s*(\d+)/g), ([,name,value]) => "PropertyType_"+name+"="+value).join(",\n    ")}
} PropertyType;`];
  for (const type of ["IPropertyValue","IPropertyValueStatics"])
    declarations.push(declareInspectableInterface(idl,type));
  const references = {
    BYTE:"u1", INT16:"i2", INT32:"i4", UINT32:"u4", INT64:"i8", UINT64:"u8",
    FLOAT:"f4", DOUBLE:"f8", boolean:"b1", GUID:"g16", HSTRING:"string",
    DateTime:"struct(Windows.Foundation.DateTime;i8)", TimeSpan:"struct(Windows.Foundation.TimeSpan;i8)",
    Point:"struct(Windows.Foundation.Point;f4;f4)", Size:"struct(Windows.Foundation.Size;f4;f4)",
    Rect:"struct(Windows.Foundation.Rect;f4;f4;f4;f4)",
  };
  for (const [type,signature] of Object.entries(references)) {
    declarations.push(declareInterface("IReference_"+type,parameterizedId("61c17706-2d65-11e0-9ae8-d48564015472",signature),
      `HRESULT (WINAPI *get_Value)(IReference_${type} *,${type} *);`));
  }
  // .NET Native uses the runtime class name to unbox XAML resources.
  const boxedNames = ["UInt8","Int16","Int32","UInt32","Int64","UInt64","Single","Double",
    "Boolean","Guid","String","DateTime","TimeSpan","Point","Size","Rect"];
  const nameCases = boxedNames.map(type => {
    const name = "Windows.Foundation.IReference`1<" +
      (["DateTime","TimeSpan","Point","Size","Rect"].includes(type) ? "Windows.Foundation." : "") + type + ">";
    return '    case PropertyType_' + type + ': return WindowsCreateString(L"' + name + '",' + name.length + ',class_name);';
  });
  const classStart = indexOf(wine,"static HRESULT STDMETHODCALLTYPE property_value_GetRuntimeClassName(");
  const classBody = indexOf(wine,"{",classStart);
  const classEnd = indexOf(wine,"\n}",classBody);
  writeFileSync(join(work,"wine-property-value.inc"),[
    wine.slice(0,indexOf(wine,"#include")),
    ...declarations,
    macros.slice(indexOf(macros,"#define DEFINE_IINSPECTABLE_("),indexOf(macros,"#define DEFINE_IINSPECTABLE_OUTER(")),
    wine.slice(indexOf(wine,"struct property_value_statics\n"),classBody+1),
    "    if (!class_name) return E_POINTER;",
    "    switch (impl_from_IPropertyValue(iface)->type) {",
    ...nameCases,
    '    default: return WindowsCreateString(L"Windows.Foundation.PropertyValue",32,class_name);',
    "    }",
    wine.slice(classEnd,indexOf(wine,"HRESULT WINAPI DllGetClassObject(")),
  ].join("\n"));
}
