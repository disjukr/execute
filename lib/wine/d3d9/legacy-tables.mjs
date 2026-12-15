// Build typed COM vtables from the pinned Windows SDK without hardcoded slot numbers.
export function legacyTables(sdk,tables,runtime=true,unsupported="D3DERR_NOTAVAILABLE",onVoid=null) {
  const out=[];
  for (const [type,count,prefix,implemented] of tables) {
    const body=sdk.match(new RegExp("struct "+type+"Vtbl\\s*\\{([^}]+)\\}"))?.[1];
    if (!body) throw Error("Missing Zig SDK vtable for "+type);
    const entries=[...body.matchAll(/\b([A-Za-z_]\w*(?:\s*\*)?)\s+\([^*;]+\*\s*(\w+)\)\(([^;]+)\)\s*;/g)];
    if (entries.length!==count || implemented.some(name=>!entries.some(entry=>entry[2]===name)))
      throw Error("Unexpected Zig SDK ABI shape for "+type+" ("+entries.length+")");
    for (const [,result,name,args] of entries) {
      if (implemented.includes(name)) continue;
      let body = "{ return "+unsupported+"; }";
      if (result !== "HRESULT") {
        body = result === "void" ? (onVoid?.(prefix,name) ?? "{}") : "{ return 0; }";
        if (!runtime) body = "{ fixture_unsupported(); }";
      }
      out.push("static "+result+" WINAPI "+prefix+"_"+name+"("+args+")"+body);
    }
    out.push("static const "+type+"Vtbl "+prefix+"_vtbl={"+entries.map(([, , name])=> "."+name+"="+prefix+"_"+name).join(",")+"};");
  }
  return out.join("\n");
}
