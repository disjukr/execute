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
  writeFileSync(join(work,"wine-oleacc.inc"),[
    body("oleacc_private.h","struct win_class_data {"),
    ...["convert_child_id","find_class_data","CreateStdAccessibleObject","variant_init_i4",
      "AccessibleObjectFromEvent","AccessibleObjectFromWindow","WindowFromAccessibleObject",
      "AccessibleChildren"].map(name=>wineFunction(main,name)),
    body("window.c","typedef struct {").replaceAll(/\bclasses\b/g,"window_classes"),
    body("client.c","typedef struct win_class_vtbl"),
  ].join("\n\n"));
}
