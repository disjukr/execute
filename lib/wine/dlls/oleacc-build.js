import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf, readText} from "../../build-tools.js";

// Keep Wine's IAccessible, IOleWindow, IEnumVARIANT and IServiceProvider
// implementations together. The SDK supplies the public COM declarations.
export function prepareOleacc(wine, work, wineFunction) {
  const root=join(wine,"dlls/oleacc");
  const main=join(root,"main.c");
  const body=(name,start)=>{
    const source=readText(join(root,name));
    return source.slice(indexOf(source,start));
  };
  // An explicit proxy class must not ask the custom control to identify
  // itself via WM_GETOBJECT. Share Wine's allocation and COM lifetime.
  const client=body("client.c","typedef struct win_class_vtbl")
    .replace("HRESULT create_client_object(HWND hwnd,", "static HRESULT create_class_client(HWND hwnd, LONG role,")
    .replace("data = find_class_data(hwnd, classes);", "data = role ? NULL : find_class_data(hwnd, classes);")
    .replace("client->role = ROLE_SYSTEM_CLIENT;", `client->role = role ? role : ROLE_SYSTEM_CLIENT;
    if (role == ROLE_SYSTEM_TEXT) client->vtbl = &edit_vtbl;`);
  writeFileSync(join(work,"wine-oleacc.inc"),[
    body("oleacc_private.h","struct win_class_data {"),
    ...["convert_child_id","find_class_data","CreateStdAccessibleObject","variant_init_i4",
      "AccessibleObjectFromEvent","AccessibleObjectFromWindow","WindowFromAccessibleObject",
      "AccessibleChildren"].map(name=>wineFunction(main,name)),
    body("window.c","typedef struct {").replaceAll(/\bclasses\b/g,"window_classes"),
    client,
    body("propservice.c","static HRESULT WINAPI AccPropServices_QueryInterface")
      .replaceAll("LPWSTR str)", "LPCWSTR str)"),
  ].join("\n\n"));
}
