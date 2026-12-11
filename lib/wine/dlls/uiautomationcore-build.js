import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export function buildUiautomationcore(zig, wine, work, out, wineFunction) {
  const sourcePath = join(wine, "dlls/uiautomationcore/uia_main.c");
  const source = readText(sourcePath);
  const providerStart = indexOf(source, "struct hwnd_host_provider {");
  const providerEnd = indexOf(source, "/***********************************************************************", providerStart);
  writeFileSync(join(work, "wine-uia-hwnd-host.inc"), [
    source.slice(0, indexOf(source, "#define COBJMACROS")),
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
    "UiaDisconnectProvider @5\nUiaReturnRawElementProvider @6\n");
  const run = (...args) => runCommand([zig, ...args], work);
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-iquote", work, "-c",
    join(import.meta.dirname, "uiautomationcore.c"), "-o", "uiautomationcore.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:uiautomationcore.dll", "/def:uiautomationcore.def", "uiautomationcore.obj",
    "user32.lib", "oleaut32.lib", "kernel32.lib");
  copyFileSync(join(work, "uiautomationcore.dll"), join(out, "uiautomationcore.dll"));
}
