import { createPackageClassResolver, stageWinRtPackageCatalog } from "/package-classes.mjs";

const ns="http://schemas.microsoft.com/appx/manifest/foundation/windows10";
const policy={
  ownerId:"Execute.App_1.0.0.0_x64__abcdefghijklm",
  executablePath:"C:\\WinRtPackage\\Notepad\\Demo.exe",
};
const app="C:\\WinRtPackage", dep="D:\\WindowsApps\\Framework", trans="E:\\Dependencies\\Text", foreign="F:\\Other";
function check(condition,label) { if (!condition) throw Error("Manifest fixture: "+label); }
function throws(fn,label) {
  let failed=false;
  try { fn(); } catch { failed=true; }
  check(failed,label);
}
function server(path,declarations) {
  return '<Extension Category="windows.activatableClass.inProcessServer"><InProcessServer><Path>'+path+'</Path>'+
    declarations.map(([id,thread])=>'<ActivatableClass ActivatableClassId="'+id+'" ThreadingModel="'+thread+'"/>').join("")+
    '</InProcessServer></Extension>';
}
function manifest(name,ext,{body="",namespace=ns,executable}={}) {
  return '<Package xmlns="'+namespace+'" xmlns:foreign="urn:incorrect">'+
    '<Identity Name="'+name+'" Publisher="CN=Execute Test" Version="1.0.0.0" ProcessorArchitecture="x64"/>'+
    (executable?'<Applications><Application Id="App" Executable="'+executable+'"/></Applications>':'')+
    '<Extensions>'+ext+'</Extensions>'+body+'</Package>';
}
function record(name,root,rank,manifestText,dependencies=[]) {
  return {packageFullName:name+"_1.0.0.0_x64__abcdefghijklm",packageRoot:root,priority:rank,
    identity:{name,publisher:"CN=Execute Test",version:"1.0.0.0",architecture:"x64",resourceId:""},
    dependencies,manifestText};
}
const depId="Execute.Framework_1.0.0.0_x64__abcdefghijklm";
const transId="Execute.Text_1.0.0.0_x64__abcdefghijklm";
const makeApp=(ext,opts={})=>record("Execute.App",app,0,
  manifest("Execute.App",ext,{executable:"Notepad\\Demo.exe",...opts}),[depId]);
const makeDep=(ext,rank=1)=>record("Execute.Framework",dep,rank,manifest("Execute.Framework",ext),[transId]);
const makeTrans=(ext,rank=2)=>record("Execute.Text",trans,rank,manifest("Execute.Text",ext));
const generic=server("App\\Server.dll",[["Execute.Shared","both"],["Execute.푸른","sta"],["Execute.Broken","mta"]]);
const dependency=server("Lib\\Server.dll",[["Execute.Shared","mta"],["Execute.Framework.Only","mta"],["Execute.Broken","both"]]);
const transit=server("Nested\\Text.dll",[["Execute.Text.Only","both"]]);
const unrelated=record("Execute.Foreign",foreign,1,manifest("Execute.Foreign",
  server("Ignore.dll",[["Execute.Unreachable","both"]])));
const ignored='<foreign:Extension Category="windows.activatableClass.inProcessServer">'+
  '<InProcessServer><Path>Ignore.dll</Path><ActivatableClass ActivatableClassId="Execute.Foreign" ThreadingModel="sta"/>'+
  '</InProcessServer></foreign:Extension>'+
  '<Extension Category="windows.activatableClass.outOfProcessServer"><OutOfProcessServer><Path>Ignored.exe</Path>'+
  '<ActivatableClass ActivatableClassId="Execute.OutOfProc"/></OutOfProcessServer></Extension>';
const wrongParent='<foreign:Wrapper><Extensions>'+server("Ignore.dll",[["Execute.NestedUnknown","both"]])+'</Extensions></foreign:Wrapper>';

export async function runPackageClassCases(pe) {
  check(pe[0]===0x4d && pe[1]===0x5a,"legally built guest PE fixture");
  const opens=[], sources=new Map();
  const add=(owner,path)=>sources.set(path.toLowerCase(),{packageFullName:owner,path,kind:"file",bytes:pe});
  add(policy.ownerId,app+"\\App\\Server.dll");
  add(depId,dep+"\\Lib\\Server.dll");
  add(transId,trans+"\\Nested\\Text.dll");
  const verifyReadable=async (path,identity)=>{
    opens.push([identity,path]);
    const source=sources.get(path.toLowerCase());
    if (!source || !(source.bytes[0]===0x4d && source.bytes[1]===0x5a)) return;
    return {kind:source.kind,path:source.path,packageFullName:source.packageFullName};
  };
  const resolver=(packs,opts={})=>createPackageClassResolver({...policy,packages:packs,verifyReadable,...opts});
  const packs=[makeDep(dependency),unrelated,makeTrans(transit),makeApp(generic+ignored,{body:wrongParent})];
  packs[1].manifestText="not XML; disconnected packages are not parsed";
  const resolve=resolver(packs);
  check(opens.length===0,"no probing before a class is selected");
  const primary=await resolve("Execute.Shared");
  check(primary.kind==="resolved" && primary.registration.classId==="Execute.Shared" &&
    primary.registration.modulePath===app+"\\App\\Server.dll" &&
    primary.registration.packageFullName===policy.ownerId && primary.registration.threadingModel==="both" &&
    Object.isFrozen(primary.registration) && Object.isFrozen(primary),"owner precedence with immutable provenance");
  const korean=await resolve("Execute.푸른");
  check(korean.kind==="resolved" && korean.registration.threadingModel==="sta","Unicode class ID");
  const direct=await resolve("Execute.Framework.Only");
  check(direct.kind==="resolved" && direct.registration.packageFullName===depId,"dependency path provenance");
  const reached=await resolve("Execute.Text.Only");
  check(reached.kind==="resolved" && reached.registration.modulePath===trans+"\\Nested\\Text.dll","transitive graph");
  for (const id of ["Execute.Unreachable","Execute.Foreign","Execute.OutOfProc","Execute.NestedUnknown","execute.shared"]) {
    check((await resolve(id)).kind==="absent","exact and reachable resolution: "+id);
  }
  check(opens.length===4,"only selected modules probed, not out-of-scope candidates");
  packs[3].manifestText="<mutated/>";
  check((await resolve("Execute.Shared")).kind==="resolved","input is snapshotted");

  const brokenApp=makeApp(server("Missing.dll",[["Execute.Broken","mta"]]));
  check((await resolver([brokenApp,makeDep(dependency),makeTrans("")])("Execute.Broken")).kind==="unavailable" &&
    opens.at(-1)[0]===policy.ownerId,"unreadable winner cannot fall through");
  const tie="Execute.Tie";
  const sameRank=resolver([makeTrans(server("Nested\\Text.dll",[[tie,"both"]]),1),
    makeApp(""),makeDep(server("Lib\\Server.dll",[[tie,"sta"]]))]);
  const before=opens.length;
  check((await sameRank(tie)).kind==="ambiguous" && opens.length===before,"equal-priority declarations are ambiguous");
  const low=resolver([makeApp(""),makeDep(server("Lib\\Server.dll",[[tie,"sta"]]),5),
    makeTrans(server("Nested\\Text.dll",[[tie,"both"]]),2)]);
  check((await low(tie)).registration.packageFullName===transId,"explicit rank, not graph traversal or input order");
  const duplicate=resolver([makeApp(server("App\\Server.dll",[[tie,"both"]])+
    server("Different.dll",[[tie,"mta"]])),makeDep(""),makeTrans("")]);
  check((await duplicate(tie)).kind==="ambiguous","duplicate in one manifest rejected");

  for(const path of [
    "..\\escape.dll","App\\..\\escape.dll","App\\&#46;&#46;\\escape.dll",".\\Server.dll",
    "D:\\outside.dll","\\outside.dll","\\\\host\\share\\outside.dll","\\\\?\\C:\\outside.dll",
    "App\\Server.dll:alternate","App\\Server.dll ","NUL.dll","App\\\\Server.dll",
    "App\\Server.exe","App\\%TEMP%\\Server.dll",
  ]) {
    throws(()=>resolver([makeApp(server(path,[["Execute.Bad","both"]])),makeDep(""),makeTrans("")]),"invalid relative DLL "+path);
  }
  const valid=server("App/Server.dll",[["Execute.Ok","both"]]);
  check((await resolver([makeApp(valid),makeDep(""),makeTrans("")])("Execute.Ok")).kind==="resolved","normal package-relative path");
  const prefixed=valid
    .replace('<Extension ', '<f:Extension xmlns:f="'+ns+'" ')
    .replace('</Extension>', '</f:Extension>');
  check((await resolver([makeApp(prefixed),makeDep(""),makeTrans("")])("Execute.Ok")).kind==="resolved",
    "same namespace with a different prefix");
  for(const raw of [
    makeApp(valid,{namespace:"urn:lookalike"}),
    {...makeApp(valid),manifestText:'<!DOCTYPE Package SYSTEM "https://example.invalid/foreign.dtd">'+makeApp(valid).manifestText},
    {...makeApp(valid),manifestText:'<!DOCTYPE Package [<!ENTITY path "../outside.dll">]>'+makeApp(valid).manifestText},
    makeApp(server("<foreign:Path>Inject.dll</foreign:Path>",[["Execute.Bad","sta"]])),
    makeApp(server("App\\Server.dll",[["Execute.Invalid","not-a-threading-model"]])),
    makeApp(valid,{executable:"Demo.exe"}),
    {...makeApp(valid),identity:{...makeApp(valid).identity,publisher:"CN=Different"}},
    {...makeApp(valid),packageRoot:"C:\\WinRtPackage\\.."},
  ]) throws(()=>resolver([raw,makeDep(""),makeTrans("")]),"malformed or unauthorized manifest rejected");
  throws(()=>resolver([makeApp(valid),makeDep(valid)]),"incomplete reachable graph");
  throws(()=>resolver([makeApp(valid),makeDep(valid),{...makeTrans(""),dependencies:[depId]}]),"cyclic reachable graph");
  throws(()=>resolver([makeApp(valid),makeDep(valid),makeTrans(""),makeTrans("")]),"duplicate package identity");

  const refused=[
    {kind:"file",path:"C:\\Other\\Server.dll",packageFullName:policy.ownerId},
    {kind:"file",path:app+"\\App\\Server.dll",packageFullName:depId},
    {kind:"directory",path:app+"\\App\\Server.dll",packageFullName:policy.ownerId},
  ];
  for (const receipt of refused) {
    const guarded=resolver([makeApp(valid),makeDep(""),makeTrans("")],{verifyReadable:async()=>receipt});
    check((await guarded("Execute.Ok")).kind==="unavailable","alias or mismatched identity rejected");
  }
  return "package graph, namespace, provenance, priority, ambiguity, and fail-closed paths";
}

export async function runPackagedActivation({runProcessGroup,module,asset,serverImage,kernelbase}) {
  const exe=policy.executablePath, file=app+"\\Notepad\\fixture-activation.bin";
  const serverPath=dep+"\\Native\\Counter.dll", gone=trans+"\\Text\\Gone.dll";
  const rejected="Execute.Fixture.ServerRejects", outOfGraph="Execute.Fixture.OutOfGraph";
  const shared="Execute.Fixture.Counter", sta="Execute.Fixture.StaOnly", missing="Execute.Fixture.MtaOnly";
  const hostReads=[];
  const mounted=new Map([[serverPath.toLowerCase(),{path:serverPath,packageFullName:depId,bytes:serverImage}],
    [gone.toLowerCase(),{path:gone,packageFullName:transId,bytes:serverImage}]]);
  const files=[
    makeApp(server("Missing.dll",[[missing,"mta"]])),
    makeDep(server("Native\\Counter.dll",[[shared,"both"],[sta,"sta"],[missing,"mta"],[rejected,"both"]])),
    makeTrans(server("Text\\Gone.dll",[["Execute.Fixture.ServerGone","both"],[rejected,"sta"]]),1),
    record("Execute.Unrelated",foreign,1,manifest("Execute.Unrelated",server("Counter.dll",[[outOfGraph,"both"]]))),
  ];
  const resolve=createPackageClassResolver({...policy,packages:files,async verifyReadable(path,id) {
    hostReads.push([id,path]);
    const data=mounted.get(path.toLowerCase());
    return data?.packageFullName===id && data.bytes[0]===0x4d && data.bytes[1]===0x5a ?
      {kind:"file",path:data.path,packageFullName:id} : undefined;
  }});
  let rejectedFake=false;
  try { await stageWinRtPackageCatalog(async()=>({kind:"absent"}),[shared]); }
  catch { rejectedFake=true; }
  check(rejectedFake,"catalog codec refuses arbitrary resolver");
  const staged=await stageWinRtPackageCatalog(resolve,[rejected,sta,shared,outOfGraph,missing,"Execute.Fixture.ServerGone"]);
  check(staged.registrations.length===3 && staged.registrations[0].modulePath===serverPath &&
    staged.registrations[1].modulePath===gone && staged.registrations[2].modulePath===serverPath,
    "wire catalog commits exact resolved dependency order and three declarations");
  check(JSON.stringify(staged.blocked)===JSON.stringify([
    {classId:missing,reason:"unavailable"},{classId:outOfGraph,reason:"absent"},
    {classId:rejected,reason:"ambiguous"},
  ]),"catalog excludes blocked class declarations");
  // Simulate a readable-when-staged file disappearing before actual open.
  // The existing process group's provider revalidates this exact path on use.
  mounted.delete(gone.toLowerCase());
  const [appImage,combase]=await Promise.all([asset("winrt-package-fixture.exe"),asset("combase-package.dll")]);
  const guestReads=[];
  let available=false;
  const execute=async mode=>{
    const assets={ [exe]:appImage,"kernelbase.dll":kernelbase,"combase.dll":combase };
    return runProcessGroup(module,assets,exe,()=>{}, {
      baseURL:new URL("/assets/",document.baseURI),commandLine:exe+" "+mode,cwd:"F:\\Other",
      async readFile(guestPath) {
        const key=guestPath.toLowerCase();
        if (!/(?:fixture-activation\.bin|counter\.dll|gone\.dll|execute-winrt-fixture\.dll)$/.test(key)) return;
        guestReads.push([mode,key]);
        if (available && key===file.toLowerCase()) return staged.bytes;
        return mounted.get(key)?.bytes;
      },
    });
  };
  check(await execute(0)===42,"no package table installed and no lookup");
  available=true;
  const bundled=await execute(1);
  check(bundled===42,"actual AMD64 cross-drive package fixture exit: "+bundled);
  check(await execute(0)===42,"later process does not inherit package table");
  const runtime=async name=>new Uint8Array(await (await fetch("/assets/"+name)).arrayBuffer());
  const ordinary=await runProcessGroup(module,{
    [exe]:await asset("winrt-activate.exe"),"kernelbase.dll":kernelbase,
    "combase.dll":await runtime("combase.dll"),"ole32.dll":await runtime("ole32.dll"),
  },exe,()=>{},{
    baseURL:new URL("/assets/",document.baseURI),commandLine:exe+" 3",
    packageData:{executablePath:exe,winrtCatalog:staged.bytes},
    async readFile(path) {
      check(path.toLowerCase()===serverPath.toLowerCase(),"unexpected runtime package path: "+path);
      return serverImage;
    },
  });
  check(ordinary===42,"runtime COM activation from the launch catalog: "+ordinary);
  check(JSON.stringify(guestReads)===JSON.stringify([[1,file.toLowerCase()],[1,gone.toLowerCase()],[1,serverPath.toLowerCase()]]),
    "no fallback from revoked, ambiguous, out-of-graph or local registrations: "+JSON.stringify(guestReads));
  check(hostReads.every(([id,path])=>id===policy.ownerId && path===app+"\\Missing.dll" ||
    id===depId && path===serverPath || id===transId && path===gone),
    "readability probed only winning declarations");
  return "verified rows activate real AMD64 DLL on another drive; scope, replay, denial and lifetime pass";
}
