// Scoped harness only. The normal asset scripts contain neither these hooks,
// host selection from a test executable name, nor an installed-font source.
const modes=["live","retire","absent","invalid","duplicate"];
const authorized=[
  ["execute-catalog-one.ttf","7acc78ae32aab23b4e11ae032be13161bdddcbbed20e91290ac8ccaf74d8792c"],
  ["execute-catalog-two.ttf","e993f0aa008775bed30d0db22c1bd8c929043525770fb75811ae871de8d794a3"],
  ["execute-catalog-truncated.ttf","0ed19f2eca246d3696a8409a3b406c6b281674c6cfa6bde31df1f779f153411e"],
];

function instrument(source, anchor, addition) {
  const parts=source.split(anchor);
  if (parts.length!==2) throw Error("Catalog harness anchor no longer unique: "+anchor);
  return parts[0]+addition+anchor+parts[1];
}

async function catalogWorkerInput(data) {
  if (data.thread || data.testWineGdiMemory!==true) return;
  const name=data.imagePath?.split(String.fromCharCode(92)).at(-1);
  const mode=modes.find(kind=>name==="gdi-catalog-"+kind+".exe");
  if (!mode) return;
  if (mode==="absent") return {mode,faces:[]};
  const faces=await Promise.all([authorized[0],authorized[mode==="invalid" ? 2 : mode==="duplicate" ? 0 : 1]]
    .map(async ([file,expected])=>{
      const response=await fetch(new URL(file,location.href),{cache:"no-store"});
      if (!response.ok) throw Error("Missing scoped catalog input");
      const buffer=await response.arrayBuffer();
      if (buffer.byteLength>65536) throw Error("Unexpected scoped font size");
      const hash=Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256",buffer)),
        b=>b.toString(16).padStart(2,"0")).join("");
      if (hash!==expected) throw Error("Unapproved scoped catalog fixture bytes");
      return new Uint8Array(buffer);
    }));
  return {mode,faces};
}

function stageCatalog(core,plan) {
  const state=()=>core.testWineGdiCatalogState();
  const insist=(valid,message)=>{ if(!valid) throw Error("Catalog fixture: "+message); };
  const generation=71;
  insist(state()===0,"new Worker does not start uninstalled");
  if (plan.mode==="absent") return;
  insist(core.testWineGdiCatalogBegin(generation)===1 && state()===1,"cannot stage generation");
  insist(core.testWineGdiCatalogBegin(generation)===0 &&
         core.testWineGdiCatalogAllocate(generation+1,0,1)===0n &&
         core.testWineGdiCatalogRetire(generation)===0 &&
         core.testWineGdiCatalogCommit(generation+1)===0 && state()===1,"foreign, early retire or replay accepted");
  for (const [index,bytes] of plan.faces.entries()) {
    const ptr=core.testWineGdiCatalogAllocate(generation,index,bytes.length);
    insist(ptr!==0n && core.testWineGdiCatalogAllocate(generation,index,bytes.length)===0n,"no unique staging buffer");
    new Uint8Array(core.memory.buffer,Number(ptr),bytes.length).set(bytes);
    bytes.fill(0); // Original Worker bytes are no longer needed or consulted.
  }
  const good=plan.mode!=="invalid" && plan.mode!=="duplicate";
  insist(core.testWineGdiCatalogCommit(generation)===Number(good) && state()===(good ? 3 : 2),
    "invalid pair committed or valid pair not installed");
  insist(core.testWineGdiCatalogBegin(generation)===0 && core.testWineGdiCatalogCommit(generation)===0,
    "generation replay after publication/rejection accepted");
}

function enteredCatalog(core,plan) {
  const state=()=>core.testWineGdiCatalogState();
  const expected=plan.mode==="absent" ? 0 : /^(invalid|duplicate)$/.test(plan.mode) ? 2 : 3;
  if (state()!==expected) throw Error("Guest AddFontMemResourceEx forged/changed fixture generation");
  if (plan.mode!=="retire") return;
  if (core.testWineGdiCatalogRetire(72)!==0 || state()!==3 ||
      core.testWineGdiCatalogRetire(71)!==1 || core.testWineGdiCatalogRetire(71)!==0 ||
      core.testWineGdiCatalogBegin(71)!==0 || core.testWineGdiCatalogBegin(72)!==0 ||
      core.testWineGdiCatalogCommit(71)!==0 || state()!==4)
    throw Error("Catalog retirement or replay checks failed");
}

function exitedCatalog(core,plan) {
  const expected={live:3,retire:4,absent:0,invalid:2,duplicate:2}[plan.mode];
  if (core.testWineGdiCatalogState()!==expected)
    throw Error("Guest RemoveFontMemResourceEx forged/changed fixture generation");
}

export function addCatalogFixtureWorkers(routes,code,loadFixture,exe) {
  const workerPath="/assets/process-worker.js", runPath="/assets/run.js";
  for (const mode of modes) routes.set("/gdi-catalog-"+mode+".exe",[exe,"application/octet-stream"]);
  for (const [name] of authorized) {
    const bytes=name.includes("truncated") ? loadFixture(authorized[1][0]).subarray(0,14) : loadFixture(name);
    routes.set("/assets/"+name,[bytes,"application/octet-stream"]);
  }
  const worker=code(workerPath).toString()+`
const modes=${JSON.stringify(modes)}, authorized=${JSON.stringify(authorized)};
const runWorker=onmessage;
onmessage=async ({data})=>{
  try {
    const fixtureFontCatalog=await (${catalogWorkerInput})(data);
    runWorker({data:fixtureFontCatalog ? {...data,fixtureFontCatalog} : data});
  } catch(e) {
    postMessage({kind:"exit",code:0xc0000142,error:String(e)});
    close();
  }
};`;
  routes.set(workerPath,[worker,"text/javascript"]);
  let run=code(runPath).toString();
  run=instrument(run,"      options.ready?.();",
    `      if (options.fixtureFontCatalog) (${stageCatalog})(core,options.fixtureFontCatalog);\n`);
  run=instrument(run,"      core.enter(exe.va+BigInt(exe.entry),exe.va,0);",
    `      if (options.fixtureFontCatalog) (${enteredCatalog})(core,options.fixtureFontCatalog);\n`);
  run=instrument(run,"    if (options.wineGdiMemoryNamespace !== undefined && !options.thread)\n",
    `    if (error===stopped && options.fixtureFontCatalog) (${exitedCatalog})(core,options.fixtureFontCatalog);\n`);
  routes.set(runPath,[run,"text/javascript"]);
}

export async function verifyCatalogWorkers(read,prefix,workerFiles,library,baseURL,run) {
  const peer=await read("execute-font-catalog.dll");
  const expected=[["absent",43],["invalid",43],["duplicate",43],["live",42],["retire",44],["live",42]];
  for (const [mode,code] of expected) {
    const name="gdi-catalog-"+mode+".exe", app=prefix+name;
    const files={...workerFiles,[app]:await read(name),[prefix+"execute-font-catalog.dll"]:peer,
      [prefix+"kernel32.dll"]:library};
    const started=[];
    const actual=await run(files,app,{
      baseURL,testWineGdiMemory:true,display:document.body,
      onShellEvent(event) {
        if (event.kind==="processStarted" && event.path.toLowerCase()===app.toLowerCase()) started.push(event.pid);
      },
    });
    if (actual!==code || started.length!==1 || !Number.isInteger(started[0]) || started[0]<=0)
      throw Error("Hosted catalog "+mode+" Worker exit "+actual+" process history "+started);
  }
  return " worker-font-catalog:42/44";
}
