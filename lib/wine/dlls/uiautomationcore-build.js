import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

// Retain the GUID and identifier columns of Wine's sorted provider tables.
// This avoids pulling COM pattern implementations into the lookup path.
function identifiers(wine) {
  const source=readText(join(wine,"dlls/uiautomationcore/uia_ids.c"));
  const header=readText(join(wine,"include/uiautomationcoreapi.h"));
  const idl=readText(join(wine,"include/uiautomationclient.idl"));
  const guids=new Map(Array.from(header.matchAll(/DEFINE_GUID\(\s*(\w+)\s*,([^;)]+)\)/g),
    ([,name,fields])=>[name,fields.split(",").map(Number)]));
  const ids=new Map(Array.from(idl.matchAll(/const long (UIA_\w+)\s*=\s*(\d+)/g),
    ([,name,value])=>[name,value]));
  return ["properties","patterns","events","control_types"].map(name=>{
    const start=indexOf(source,"default_uia_"+name+"[] = {");
    const table=source.slice(start,indexOf(source,"\n};",start));
    const rows=Array.from(table.matchAll(/\{\s*&(\w+),\s*(UIA_\w+)/g),([,key,id])=>{
      const g=guids.get(key);
      if (!ids.has(id) || g?.length!==11 || !g.every(Number.isInteger))
        throw Error("Missing UI Automation identifier "+key+" / "+id);
      return "{{"+g.slice(0,3)+",{"+g.slice(3)+"}},"+ids.get(id)+"},";
    });
    if (!rows.length || rows.length!==table.match(/\{\s*&/g)?.length)
      throw Error("Incomplete UI Automation table "+name);
    return "static const struct automation_id "+name+"[]={\n"+rows.join("\n")+"\n};";
  }).join("\n");
}

function writeUia(wine, work, wineFunction) {
  writeFileSync(join(work,"wine-uia-ids.inc"),identifiers(wine));
  const sourcePath = join(wine, "dlls/uiautomationcore/uia_main.c");
  const source = readText(sourcePath);
  const providerStart = indexOf(source, "struct hwnd_host_provider {");
  const providerEnd = indexOf(source, "/***********************************************************************", providerStart);
  writeFileSync(join(work, "wine-uia-hwnd-host.inc"), [
    source.slice(0, indexOf(source, "#define COBJMACROS")),
    source.slice(indexOf(source, "struct uia_object_wrapper\n"), indexOf(source, "\n",indexOf(source, "static IUnknown uia_reserved_ma_iface"))),
    wineFunction(sourcePath, "UiaGetReservedMixedAttributeValue"),
    wineFunction(sourcePath, "UiaGetReservedNotSupportedValue"),
    source.slice(providerStart, providerEnd),
    wineFunction(sourcePath, "UiaHostProviderFromHwnd"),
    wineFunction(join(wine,"dlls/uiautomationcore/uia_client.c"), "get_hwnd_from_provider"),
    wineFunction(join(wine,"dlls/uiautomationcore/uia_utils.c"), "write_runtime_id_base"),
  ].join("\n"));
  writeFileSync(join(work,"wine-uia-return.inc"),
    wineFunction(join(wine,"dlls/uiautomationcore/uia_provider.c"),"UiaReturnRawElementProvider"));
  writeFileSync(join(work, "uiautomationcore.def"),
    "LIBRARY uiautomationcore.dll\nEXPORTS\nUiaHostProviderFromHwnd @1\n" +
    "UiaNodeFromProvider @2\nUiaNodeRelease @3\nUiaGetRuntimeId @4\n" +
    "UiaDisconnectProvider @5\nUiaReturnRawElementProvider @6\n" +
    "UiaLookupId @7\nUiaClientsAreListening @8\nDllGetClassObject @9\n" +
    "UiaGetReservedMixedAttributeValue @10\nUiaGetReservedNotSupportedValue @11\n" +
    "UiaRaiseAutomationEvent @12\nUiaRaiseAutomationPropertyChangedEvent @13\n" +
    "UiaRaiseStructureChangedEvent @14\nUiaRaiseNotificationEvent @15\n" +
    "UiaRaiseTextEditTextChangedEvent @16\n");
}

export function buildUiautomationcoreI386(wine, work, out, wineFunction, run) {
  writeUia(wine,work,(file,name)=>wineFunction(readText(file),name));
  run("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-iquote",work,"-c",join(import.meta.dirname,"uiautomationcore.c"),"-o","uia32.obj");
  run("lld-link","/lldmingw","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no",
    "/base:0x67900000","/def:uiautomationcore.def","/implib:i386-uiautomationcore.lib",
    "/out:"+join(out,"i386-uiautomationcore.dll"),"uia32.obj","graphics-user32.lib",
    "i386-oleaut32.lib","i386-ole32.lib","i386-kernel32.lib");
}

export function buildUiautomationcore(zig, wine, work, out, wineFunction) {
  writeUia(wine, work, wineFunction);
  const run = (...args) => runCommand([zig, ...args], work);
  writeFileSync(join(work,"uia-combase.def"),"LIBRARY combase.dll\nEXPORTS\nCoCreateFreeThreadedMarshaler\n");
  run("dlltool","-m","i386:x86-64","-d","uia-combase.def","-l","uia-combase.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-iquote", work, "-c",
    join(import.meta.dirname, "uiautomationcore.c"), "-o", "uiautomationcore.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:uiautomationcore.dll", "/def:uiautomationcore.def", "uiautomationcore.obj",
    "user32.lib", "oleaut32.lib", "uia-combase.lib", "kernel32.lib");
  copyFileSync(join(work, "uiautomationcore.dll"), join(out, "uiautomationcore.dll"));
}
