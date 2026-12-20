import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {indexOf,readText} from "../../build-tools.js";

export const embeddedObjectExports={OleSetContainedObject:2,OleRun:1,OleLockRunning:3,OleIsRunning:1,OleCreate:7};

// The IRunnableObject helpers only depend on the guest's COM vtables.
export function writeEmbeddedObjects(wine,work) {
  const source=readText(join(wine,"dlls/ole32/ole2.c"));
  const helpers=Object.keys(embeddedObjectExports).filter(name=>name!=="OleCreate").map(name=>{
    const start=indexOf(source,"\n"+(name==="OleIsRunning" ? "BOOL" : "HRESULT")+" WINAPI "+
      (name==="OleRun" ? "DECLSPEC_HOTPATCH " : "")+name+"(")+1;
    return source.slice(start,indexOf(source,"\n}",start)+2).replace("DECLSPEC_HOTPATCH ","");
  });
  writeFileSync(join(work,"wine-runnable.inc"),
    source.slice(0,indexOf(source,"#include"))+helpers.join("\n\n")+"\n");
}
