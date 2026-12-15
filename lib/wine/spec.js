// Read the named and ordinal exports visible to one PE architecture.
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";

export function wineSpec(wine,stem,x86) {
  const rows=new Map();
  const file=join(wine,stem,stem+".spec");
  if (existsSync(file)) for (const [i,line] of readFileSync(file,"utf8").split(/\r?\n/).entries()) {
    const m=/^(@|\d+)\s+(\w+)\s+((?:-[^\s]+\s+)*)([^\s(]+)\s*(?:\([^)]*\))?\s*(\S+)?/.exec(line.split("#")[0].trim());
    if (!m) continue;
    const [,ordinal,type,flags,name,target]=m;
    const arch=flags.match(/-arch=([^\s]+)/)?.[1].split(",") ?? [];
    const matches=a=>(x86 ? ["win32","i386"] : ["win64","x86_64"]).includes(a);
    const other=x86 ? /-(x86_64|win64|arm|arm64)\s/ : /-(i386|win32|arm|arm64)\s/;
    if (other.test(flags) || arch.some(a=>a[0]==="!" && matches(a.slice(1))) ||
        (arch.some(a=>a[0]!=="!") && !arch.some(matches))) continue;
    let route="source-review";
    if (type==="stub") route="wine-stub";
    else if (flags.includes("-import") || target?.includes(".")) route="wine-import-or-forward";
    const row={route,type,name,ordinal,target:target ?? "",importName:flags.includes("-import") ? target ?? name : null,
      location:stem+"/"+stem+".spec:"+(i+1)};
    if (name!=="@" && !flags.includes("-noname")) rows.set(name,row);
    if (ordinal!=="@") rows.set("#"+ordinal,row);
  }
  return rows;
}
