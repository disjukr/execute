import { runProcessGroup } from "/process-group.js";
import { canonicalGuestPath, createWorkspacePicker } from "/workspace-picker.js";

const root="C:\\Workspace";
const projects=root+"\\Projects";
const unicode=projects+"\\日本어.txt";
const existing=root+"\\Existing.txt";
const fresh=root+"\\新しい.txt";
const names=new Map([
  [root.toLowerCase(),"directory"],[projects.toLowerCase(),"directory"],
  [unicode.toLowerCase(),"file"],[existing.toLowerCase(),"file"],
  [(projects+"\\skip.exe").toLowerCase(),"file"],
]);
const listings=new Map([
  [root,[{name:"Projects",kind:"directory"},{name:"Existing.txt",kind:"file"},
    {name:"../escape.txt",kind:"file"},{name:"NUL.txt",kind:"file"}]],
  [projects,[{name:"日本어.txt",kind:"file"},{name:"skip.exe",kind:"file"}]],
]);
const accesses=[], choices=[];
const audit=(op,raw)=>{
  const path=canonicalGuestPath(raw);
  if (path.toLowerCase()!==root.toLowerCase() && !path.toLowerCase().startsWith(root.toLowerCase()+"\\"))
    throw Error("Fixture detected a workspace scope escape");
  accesses.push([op,path]);
  return path;
};
const controller=new AbortController();
const pick=createWorkspacePicker({
  root,
  list: async raw=>listings.get(audit("list",raw)) ?? [],
  stat: async raw=>names.get(audit("picker stat",raw).toLowerCase()),
  canWrite:async raw=>[existing,fresh].includes(audit("writable check",raw)),
});
const status=document.querySelector("#result");
const fixturePicker=async (request,signal)=>{
  const response=await pick(request,signal);
  choices.push(response);
  return response;
};
async function asset(name) {
  const value=await fetch("/assets/"+name);
  if (!value.ok) throw Error("Fixture could not read "+name);
  return new Uint8Array(await value.arrayBuffer());
}
try {
  const module=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
  const app="C:\\file-dialog-browser.exe";
  const files=Object.fromEntries(await Promise.all([
    ...["comdlg32.dll","kernelbase.dll","shell32.dll"].map(async name=>[name,await asset(name)]),
    asset("file-dialog-browser.exe").then(bytes=>[app,bytes]),
  ]));
  const code=await runProcessGroup(module,files,app,()=>{}, {
    baseURL:new URL("/assets/",document.baseURI),
    display:document.querySelector("#guest"),
    signal:controller.signal,
    fixturePicker,
    statFile:async raw=>{
      const kind=names.get(audit("guest stat",raw).toLowerCase());
      return kind ? {kind} : undefined;
    },
    readFile:async ()=>undefined,
  });
  status.dataset.choices=JSON.stringify(choices);
  status.dataset.accesses=JSON.stringify(accesses);
  status.dataset.freshCreated=String(names.has(fresh.toLowerCase()));
  status.textContent="Exit code "+code;
} catch (error) {
  status.textContent=String(error);
}
