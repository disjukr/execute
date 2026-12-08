import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { readText } from "../../build-tools.js";
import { readWineWin32uAmd64Table } from "./abi.mjs";

export function generateWineWin32uServices(wine, work) {
  const table = readWineWin32uAmd64Table(readText(join(wine, "dlls/win32u/win32syscalls.h")));
  const service = table.get("NtUserCallHwnd");
  if (service?.argumentSlots !== 2) throw Error("Unexpected Wine NtUserCallHwnd ABI");

  // The selectors in this enum are Wine-specific, not Win32k syscall numbers.
  const ntuser = readText(join(wine, "include/ntuser.h"));
  const block = /\/\* NtUserCallHwnd codes, not compatible with Windows \*\/\s*enum\s*\{([^}]+)\}/.exec(ntuser)?.[1];
  if (!block) throw Error("Pinned Wine NtUserCallHwnd selector enum not found");
  const selectors = block.replace(/\/\*[^*]*\*\//g, "").split(",").map(name => name.trim()).filter(Boolean);
  if (selectors.some(name => !/^\w+$/.test(name)))
    throw Error("Unexpected Wine NtUserCallHwnd selector declaration");
  const selector = selectors.indexOf("NtUserCallHwnd_IsWindow");
  if (selector < 0) throw Error("Pinned Wine IsWindow selector not found");
  const constants = {
    WINE_NTUSER_CALL_HWND_SERVICE: service.number,
    WINE_NTUSER_IS_WINDOW_SELECTOR: selector,
    // Execute extension, not an upstream Wine or Windows selector. The
    // optional full Wine USER32 overlay uses this exact, reserved value.
    EXECUTE_IS_WINDOW_IN_DESTROY_SELECTOR: 0x45584501,
  };
  writeFileSync(join(work, "win32u-services.h"), Object.entries(constants)
    .map(([name, value]) => `#define ${name} ${value}\n`).join(""));
  return Object.entries(constants).map(([name, value]) => `const ${name} = ${value};`);
}
