import { runProcessGroup } from "/process-group.js";
import { runPackageClassCases, runPackagedActivation } from "/package-class-cases.mjs";

const result=document.querySelector("output");
const dir="C:\\WinRtFixture\\", app=dir+"winrt-activate.exe";
const paths=[];
async function asset(name) {
  const response=await fetch("/fixtures/"+name);
  if (!response.ok) throw Error("Cannot load "+name);
  return new Uint8Array(await response.arrayBuffer());
}
try {
  const module=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
  const named=await asset("execute-winrt-fixture.dll");
  const noFactory=await asset("execute-winrt-no-factory.dll");
  const files={ [app]:await asset("winrt-activate.exe"),
    "kernelbase.dll":new Uint8Array(await (await fetch("/assets/kernelbase.dll")).arrayBuffer()),
    "combase.dll":await asset("combase.dll"),"ole32.dll":await asset("ole32.dll") };
  const execute=async mode=>runProcessGroup(module,files,app,()=>{},{
    baseURL:new URL("/assets/",document.baseURI),
    cwd:"D:\\OtherCwd\\",
    commandLine:app+" "+mode,
    async readFile(requested) {
      const path=requested.toLowerCase();
      if (!path.includes("execute-winrt-")) return;
      paths.push([mode,path]);
      const base=dir.toLowerCase();
      if (path===base+"execute-winrt-fixture.dll") return named;
      if (path===base+"execute-winrt-no-factory.dll") return noFactory;
    },
  });
  const absent=await execute(0), active=await execute(2);
  const packageProof=await runPackageClassCases(named);
  const packagedActivation=await runPackagedActivation({runProcessGroup,module,asset,
    serverImage:named,kernelbase:files["kernelbase.dll"]});
  const apartmentPath=dir+"winrt-apartment-fixture.exe";
  const apartment=await runProcessGroup(module,{
    [apartmentPath]:await asset("winrt-apartment-fixture.exe"),
    "combase-apartment-fixture.dll":await asset("combase-apartment-fixture.dll"),
    "combase.dll":await asset("combase-apartment-forward.dll"),
    "ole32.dll":await asset("ole32-apartment.dll"),
    "kernelbase.dll":files["kernelbase.dll"],
  },apartmentPath,()=>{},{
    baseURL:new URL("/assets/",document.baseURI),
    commandLine:apartmentPath+" 1",
  });
  result.textContent=JSON.stringify({absent,active,paths,packageProof,packagedActivation,apartment});
} catch(error) {
  result.textContent=String(error);
}
