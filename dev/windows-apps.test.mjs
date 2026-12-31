// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {test} from "node:test";
import {mkdirSync,mkdtempSync,readFileSync,realpathSync,rmSync,symlinkSync,unlinkSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {dirname,join} from "node:path";
import {request} from "node:http";
import {TextWriter,Uint8ArrayReader,ZipReader} from "@zip.js/zip.js";
import {installedFiles} from "../lib/tests/installed-files.ts";
import {profileRegistry} from "../lib/tests/chrome-profile.ts";
import {appInputs,appServer,samplePDF} from "./windows-apps.mjs";
import {blenderInputs,mesaFiles} from "./windows-blender.mjs";
import {godotInputs} from "./windows-godot.mjs";
import {helltakerInputs} from "./windows-helltaker.mjs";
import {liveCpuAssets,tier1Assets} from "./pulmu-live.mjs";
import {pulmuCompilerSection,pulmuWorkerSources,workerStart,workerEnd} from "../pulmu/runtime/js/build.mjs";
import {parseWindowsTestArgs,windowsTestPort,windowsTestRuntime,windowsTestUrl} from "./windows-test-runtime.mjs";

test("Windows launchers share one runtime and forward automatic promotion overrides",()=>{
  const parse=(...args)=>parseWindowsTestArgs({},args);
  assert.equal(parse().tier3,undefined);
  assert.equal(parse().tier2,undefined);
  assert.equal(parse("--tier2","--no-tier3").tier2,true);
  assert.equal(parse("--tier2","--no-tier3").tier3,false);
  assert.equal(parse("--no-tier2").tier2,false);
  assert.throws(()=>parse("--no-tier2","--tier2"),/Choose --tier2/);
  assert.equal(parse("--no-tier3").tier3,false);
  assert.equal(parse("--tier3").tier3,true);
  const live=(...args)=>parseWindowsTestArgs({"live-cpu":{type:"boolean"}},["--live-cpu",...args]);
  assert.equal(live()["live-cpu"],true);
  assert.equal(live("--runtime",".").runtime,".");
  const solo=(...args)=>parseWindowsTestArgs({tier0:{type:"boolean"},tier1:{type:"boolean"}},["--tier0",...args]);
  assert.equal(solo().tier0,true);
  assert.equal(solo("--runtime",".").tier0,true);
  for (const mode of ["--tier1","--tier2","--tier3"])
    assert.throws(()=>solo(mode),/Choose --tier0/);
  assert.equal(windowsTestRuntime(parse("--runtime",".")),process.cwd());
  assert.throws(()=>parse("--runtime",".","--rebuild"),/Choose --runtime/);
  const server={address:()=>({port:1234})};
  const url=options=>windowsTestUrl(server,"/app/test.html",options);
  assert.equal(url(parse()),"http://127.0.0.1:1234/app/test.html");
  assert.equal(url(parse("--trace-pulmu")),"http://127.0.0.1:1234/app/test.html#trace-pulmu");
  assert.equal(parse("--trace-pulmu").tier3,undefined);
  assert.throws(()=>parse("--no-tier3","--tier3"),/Choose --tier3/);
  assert.throws(()=>parse("--no-unknown"),/Unknown option/);
});

test("launcher ports default to ephemeral and accept only TCP port numbers",()=>{
  assert.equal(windowsTestPort(),0);
  for (const port of ["1","4173","65535"]) assert.equal(windowsTestPort(port),Number(port));
  for (const value of ["","0","65536","1.5","127.0.0.1:8000","pipe","-1"," 4173","0x10"])
    assert.throws(()=>windowsTestPort(value),/--port/);
});

function setup(t) {
  const temp=realpathSync(tmpdir());
  const root=mkdtempSync(join(temp,"execute-apps-"));
  t.after(()=>{
    assert.equal(dirname(realpathSync(root)),temp);
    rmSync(root,{recursive:true});
  });
  const file=(name,value=name)=>{
    const path=join(root,name);
    mkdirSync(dirname(path),{recursive:true});
    writeFileSync(path,value);
    return path;
  };
  return {file,root};
}

test("Helltaker exposes Unity, Mono and dialogue files on the isolated Direct3D desktop",t=>{
  const {root,file}=setup(t);
  const game=join(root,"Game");
  const names=["Helltaker.exe","UnityPlayer.dll","Helltaker_Data/globalgamemanagers",
    "Helltaker_Data/Managed/Assembly-CSharp.dll","MonoBleedingEdge/EmbedRuntime/mono-2.0-bdwgc.dll",
    "localHM/scene.json","local/m.json"];
  for (const name of names.slice(0,-1)) file("Game/"+name);
  assert.throws(()=>helltakerInputs({game}),/m\.json/);
  file("Game/local/m.json");
  for (const name of ["other.exe","helltaker.zip","local/save.bak","save/game","Helltaker_Data/.git/config"])
    file("Game/"+name);
  const {inputs,manifest}=helltakerInputs({game});
  assert.equal(manifest.isolated,"d3d11");
  assert.deepEqual(manifest.shortcuts,[{app:"helltaker",label:"Helltaker",path:"C:\\Game\\Helltaker.exe",
    cwd:"C:\\Game",d3d11Preview:true}]);
  assert.deepEqual(inputs.slice().sort(),names.map(name=>join(game,name)).sort());
  assert.deepEqual(manifest.files.map(f=>f.path).sort(),names.map(n=>"C:\\Game\\"+n.replaceAll("/","\\")).sort());
});

test("Vulkan shortcuts load only the requested Windows app and guest project",async t=>{
  const {file,root}=setup(t);
  const exe=file("Godot/bin.exe");
  file("Godot/editor_data/recent");
  const project=join(root,"Demo");
  file("Demo/project.godot");
  file("Demo/한글/icon.png.import");
  file("Demo/.godot/imported/host-cache");
  file("Demo/.git/HEAD");
  const {inputs,manifest}=godotInputs({exe,project});
  assert.equal(manifest.isolated,"vulkan");
  assert.deepEqual(manifest.files.map(f=>f.path).sort(),[
    "C:\\Godot\\Godot.exe","C:\\Godot\\_sc_","C:\\Project\\override.cfg",
    "C:\\Project\\project.godot","C:\\Project\\한글\\icon.png.import",
  ]);
  assert.equal(inputs[0],exe);
  assert.match(inputs.at(-1).toString(),/renderer\/rendering_method="mobile"/);
  const override=file("Demo/override.cfg");
  const existing=godotInputs({exe,project,method:"forward_plus"});
  assert.equal(existing.inputs.length,inputs.length);
  assert.ok(existing.inputs.includes(override));
  assert.equal(manifest.prepare,undefined);
  assert.ok(manifest.shortcuts[0].args.includes("--editor"));
  const {manifest:play}=godotInputs({exe,project,play:true,method:"forward_plus"});
  assert.deepEqual(play.prepare.args,["--headless","--path","C:\\Project","--import"]);
  assert.equal(play.prepare.path,play.shortcuts[0].path);
  assert.deepEqual(play.shortcuts[0].args,["--rendering-driver","vulkan","--rendering-method",
    "forward_plus","--single-window","--path","C:\\Project"]);
  assert.equal(godotInputs({exe,manager:true}).inputs.length,2);
  assert.throws(()=>godotInputs({exe,project:root}),/Missing project.godot/);
  assert.throws(()=>godotInputs({exe,project,method:"gl_compatibility"}),/--method/);
  file("Blender Foundation/Blender 5.2/blender.exe");
  const blender=await blenderInputs(undefined,root);
  assert.equal(blender.manifest.isolated,"vulkan");
  assert.ok(!blender.manifest.files.some(f=>/opengl32|gallium/i.test(f.path)));
  assert.deepEqual(blender.manifest.shortcuts[0].args.slice(-2),["--gpu-backend","vulkan"]);
});

test("Chrome and apps reuse a complete runtime without overwriting live sessions",t=>{
  const {file,root}=setup(t);
  execFileSync("git",["init","-q"],{cwd:root,windowsHide:true});
  file("lib/build.js",`
    const fs=require("node:fs"),path=require("node:path");
    const output=process.argv.at(-1);
    for (const folder of ["tests","assets","licenses"]) fs.mkdirSync(path.join(output,folder));
    fs.copyFileSync("LICENSE",path.join(output,"licenses/LICENSE"));
    fs.copyFileSync("LICENSES/extra.txt",path.join(output,"licenses/extra.txt"));
    for (const name of ["assets/process.wasm","assets/run.js","licenses/Pulmu",
                        "assets/process-worker.js","assets/server-worker.js","assets/pulmu-compiler-worker.js",
                        "tests/windows-apps.html","tests/windows-chrome.html"])
      fs.copyFileSync("lib/source.c",path.join(output,name));
  `);
  const start=(force=false)=>windowsTestRuntime(force,root);
  file("LICENSE","original");
  file("LICENSES/extra.txt","component");
  file("lib/source.c","first");
  const first=start();
  assert.equal(start(),first);
  file("pulmu/compiler/compiler.mbt","updated compiler");
  const live={"live-cpu":true};
  assert.equal(start(live),first);
  const updated=start();
  assert.notEqual(updated,first);
  assert.equal(start(),updated);
  file("build/example.log","local");
  assert.equal(start(),updated);
  file("pulmu/runtime/js/policy.js","new worker API");
  assert.notEqual(start(live),updated);
  file("lib/source.c","other");
  const liveUpdated=start(live);
  assert.equal(readFileSync(join(liveUpdated,"assets/run.js"),"utf8"),"other");
  const second=start();
  assert.notEqual(second,first);
  assert.equal(readFileSync(join(first,"assets/run.js"),"utf8"),"first");
  assert.equal(readFileSync(join(second,"assets/run.js"),"utf8"),"other");
  const fresh=start(true);
  assert.notEqual(fresh,second);
  assert.equal(start(),fresh);
  file("LICENSE","updated notice");
  const revised=start();
  assert.notEqual(revised,fresh);
  assert.equal(readFileSync(join(fresh,"licenses/LICENSE"),"utf8"),"original");
  assert.equal(readFileSync(join(revised,"licenses/LICENSE"),"utf8"),"updated notice");
  file("LICENSES/extra.txt","updated component");
  const changed=start();
  assert.notEqual(changed,revised);
  assert.equal(readFileSync(join(changed,"licenses/extra.txt"),"utf8"),"updated component");
  assert.equal(start(),changed);
  for (const file of ["tests/windows-chrome.html","assets/process-worker.js","assets/pulmu-compiler-worker.js",
                      "assets/server-worker.js","assets/process.wasm","licenses/LICENSE","licenses/Pulmu"]) {
    const current=start();
    unlinkSync(join(current,file));
    assert.notEqual(start(),current);
  }
});

test("only selected program data, fonts and generated samples are mapped",async t=>{
  const {file,root}=setup(t);
  const paths={
    sumatra:file("portable/SumatraPDF.exe"),bandizip:file("archiver/Bandizip.exe"),
    bandiview:file("viewer/BandiView.exe"),blender:file("render/blender.exe"),
  };
  for (const f of ["portable/history.txt","portable/unknown.dll","archiver/private.txt","viewer/Updater.exe",
    "render/5.2/scripts/__pycache__/thing.pyc","render/notes.txt","fonts/private.ttf"]) file(f);
  for (const f of ["archiver/ark.x64.dll","archiver/langs/ko.txt","viewer/bv.exe","viewer/config.ini",
    "render/blender.shared/runtime.dll","render/5.2/scripts/a.py","fonts/malgun.ttf"]) file(f);
  const {manifest,inputs}=await appInputs({...paths,open:"convert"},{fonts:join(root,"fonts")});
  const files=manifest.files.map(f=>f.path);
  assert.equal(manifest.shortcuts.length,4);
  assert.equal(manifest.open,"convert");
  assert.equal(files.length,14);
  const local=await appInputs({sumatra:paths.sumatra,open:"file"},{});
  assert.equal(local.manifest.open,"file");
  assert.deepEqual(local.manifest.files.map(f=>f.path),
    ["C:\\Program Files\\SumatraPDF\\SumatraPDF.exe","C:\\Samples\\sample.zip",
      "C:\\Samples\\pages.pdf","C:\\Samples\\메모.txt"]);
  assert.equal(files.some(f=>/private|history|unknown|Updater|pyc|notes/i.test(f)),false);
  assert.equal(JSON.stringify(manifest).includes(JSON.stringify(root).slice(1,-1)),false);
  assert.equal(manifest.fonts["malgun.ttf"],"Malgun Gothic");
  const zip=inputs[files.indexOf("C:\\Samples\\sample.zip")];
  const reader=new ZipReader(new Uint8ArrayReader(zip),{useWebWorkers:false});
  try {
    const [entry]=await reader.getEntries();
    assert.equal(entry.filename,"자료/한글.txt");
    assert.equal(await entry.getData(new TextWriter(),{checkSignature:true}),"Execute 42");
  } finally {await reader.close();}
  await assert.rejects(appInputs({sumatra:paths.sumatra,open:"render"},{}),/Unavailable/);
  await assert.rejects(appInputs({sumatra:paths.bandizip},{}),/Expected SumatraPDF/);
  await assert.rejects(appInputs({},{}),/No local apps/);
});

test("the searchable PDF has a collapsible outline linking all three pages and valid xref offsets",()=>{
  const pdf=samplePDF().toString("ascii");
  assert.equal(pdf.match(/\/Type \/Page\b/g).length,3);
  assert.equal(pdf.match(/Execute \/ 0[123]/g).length,3);
  const offset=Number(pdf.match(/startxref\n(\d+)/)[1]);
  const [marker,range,free,...entries]=pdf.slice(offset).split("\n");
  assert.deepEqual([marker,range,free],["xref","0 15","0000000000 65535 f "]);
  for (let i=0;i<14;i++) assert.ok(pdf.startsWith((i+1)+" 0 obj",Number(entries[i].slice(0,10))));
  assert.match(pdf,/\/PageMode \/UseOutlines \/Outlines 10 0 R/);
  assert.deepEqual(Array.from(pdf.matchAll(/\/Parent 11 0 R.*?\/Dest \[(\d+) 0 R \/Fit\]/g),m=>m[1]),["4","6","8"]);
  for (const [,size,commands] of pdf.matchAll(/\/Length (\d+) >>\nstream\n([\s\S]*?)endstream/g))
    assert.equal(commands.length,Number(size));
});

test("the guest fetches each source once and keeps edits, moves and deletions local",async()=>{
  let loads=0;
  const path="C:\\Sample\\one.txt",link="C:\\Sample\\two.txt",moved="C:\\Sample\\three.txt";
  const {storage,fileSystem}=installedFiles([{path,size:5}],async(i,size)=>{
    assert.deepEqual([i,size],[0,5]);
    loads++;
    return new Blob(["hello"]);
  });
  assert.equal(fileSystem.stat(path).size,5);
  assert.equal(loads,0);
  assert.equal(storage.createHardLink(link,path),"created");
  assert.equal(storage.moveFile(path,moved,false),"moved");
  const [a,b]=await Promise.all([fileSystem.readFile(link),fileSystem.readFile(moved)]);
  assert.equal(a,b);
  assert.equal(await a.text(),"hello");
  assert.equal(loads,1);
  storage.writeFile(link,new Blob(["new"]));
  assert.equal(fileSystem.stat(moved).size,3);
  assert.equal(await fileSystem.readFile(moved).text(),"new");
  storage.removeFile(moved);
  assert.equal(fileSystem.readFile(moved),undefined);
  assert.equal(loads,1);
});

test("a clean app profile exposes empty user and machine policy keys for notification",()=>{
  const registry=profileRegistry({});
  for (const view of [32,64]) for (const hive of ["HKEY_CURRENT_USER","HKEY_LOCAL_MACHINE"]) {
    const key={view,hive,path:"Software\\Policies"};
    assert.equal(registry.hasKey(key),true);
    assert.equal(registry.enumerateKey(key,0),undefined);
    assert.equal(registry.enumerateValue(key,0),undefined);
    assert.equal(registry.hasKey({...key,path:key.path+"\\Nonexistent"}),false);
  }
});

test("guest profile registry points to writable local folders in both views",()=>{
  const {storage}=installedFiles([{path:"C:\\Program Files\\app.exe",size:1}],
    async()=>assert.fail("unexpected program read"));
  const registry=profileRegistry({},storage);
  for (const view of [32,64]) {
    const path="Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
    const key={path,view,hive:"HKEY_CURRENT_USER"};
    for (const [name,suffix] of [["AppData","Roaming"],["Local AppData","Local"],
      ["{A520A1A4-1780-4FF6-BD18-167343C5AF16}","LocalLow"]]) {
      const {type,bytes}=registry.readValue(key,name);
      assert.equal(type,1);
      const directory="C:\\Users\\User\\AppData\\"+suffix;
      assert.equal(Buffer.from(bytes).toString("utf16le"),directory+"\0");
      assert.equal(storage.stat(directory).kind,"directory");
      const file=directory+"\\prefs-"+view;
      storage.writeFile(file,new Blob(["ok"]));
      assert.equal(storage.stat(file).size,2);
    }
  }
});

test("the isolated Blender launcher rejects missing and modified Mesa inputs",async t=>{
  const {root,file}=setup(t);
  file("Blender Foundation/Blender 5.2/blender.exe","test guest");
  assert.throws(()=>mesaFiles(root),/Expected a local Mesa/);
  file("opengl32.dll","different graphics driver");
  await assert.rejects(blenderInputs(root,root),/Unexpected SHA-256.*opengl32/);
});

test("Tier 1 keeps an empty page registry for baseline sharing",t=>{
  const {root,file}=setup(t);
  const source="const pulmuManifest = {files:[1],images:{one:1},pages:{two:2}};";
  const path=file("assets/server-worker.js",source);
  const live=new Map([["server-worker.js",Buffer.from(source+"\ndelete pulmuManifest.pages;")],
    ["run.js",Buffer.from("test")]]);
  assert.throws(()=>tier1Assets(root,{tier2:true}),/Choose/);
  assert.throws(()=>tier1Assets(root,{tier3:true}),/Choose/);
  for (const overrides of [undefined,live]) {
    const manifest={};
    const assets=tier1Assets(root,manifest,overrides);
    assert.equal(manifest.tier3,false);
    assert.equal(assets.get("run.js"),overrides?.get("run.js"));
    const tables=Function(assets.get("server-worker.js")+"\nreturn pulmuManifest")();
    assert.deepEqual(tables,{files:[],images:{},pages:{}});
  }
  assert.equal(readFileSync(path,"utf8"),source);
  assert.equal(live.get("server-worker.js").toString(),source+"\ndelete pulmuManifest.pages;");
});

test("Helltaker compares three baseline schedulers with a single process image",t=>{
  const {root,file}=setup(t);
  const mode=(name,...args)=>parseWindowsTestArgs({
    "tier1-mode":{type:"string"},tier0:{type:"boolean"},
  },["--tier1-mode",name,...args]);
  assert.throws(()=>mode("other"),/--tier1-mode/);
  for (const flag of ["--tier0","--tier3"])
    assert.throws(()=>mode("worker",flag),/--tier1-mode/);
  const server="const pulmuManifest = {};\n";
  file("assets/server-worker.js",server+"createPulmuBaselineBroker(compilePage,notifyCpu);");
  const read=name=>readFileSync(new URL("../"+name,import.meta.url),"utf8");
  const proc=read("pulmu/tier1/baseline/broker.mjs")+read("lib/browser/process-worker.js");
  const path=file("assets/process-worker.js",proc);
  for (const name of ["sync","module","worker"]) {
    const options=mode(name,"--runtime",root);
    assert.equal(options.tier1,true);
    const manifest={};
    const assets=tier1Assets(root,manifest,undefined,options);
    const worker=assets.get("process-worker.js")?.toString()??proc;
    assert.equal(worker.includes("pages, baseline,"),name!=="sync");
    assert.equal(worker.includes("baseline.offload=false;"),name==="module");
    assert.equal(assets.get("server-worker.js").includes("createPulmuBaselineBroker(compilePage,notifyCpu)"),name==="worker");
    assert.equal(manifest.tier3,false);
    assert.equal(assets.has("process.wasm"),false);
    assert.equal(assets.has("run.js"),false);
  }
  assert.equal(readFileSync(path,"utf8"),proc);
  file("assets/server-worker.js",server);
  assert.throws(()=>tier1Assets(root,{},undefined,mode("module")),/Unknown Pulmu adapter/);
});

test("Tier 0 forbids JIT promotion and keeps host services available",t=>{
  const {root,file}=setup(t);
  const server="const pulmuManifest = {};\ncreatePulmuBaselineBroker(compilePage,notifyCpu);";
  file("assets/server-worker.js",server);
  const live=new Map([["run.js",Buffer.from("space.lookupBlock; longMode: !compat, tier: 1, warmup, follow:")]]);
  const options={tier0:true},manifest={};
  const assets=tier1Assets(root,manifest,live,options);
  assert.equal(manifest.tier3,false);
  assert.ok(assets.get("server-worker.js").includes("createPulmuBaselineBroker(undefined,notifyCpu)"));
  const source=assets.get("run.js").toString();
  assert.match(source,/longMode: !compat, tier: 0,/);
  assert.match(source,/throw Error\("Unexpected Pulmu promotion"\)/);
  assert.match(source,/space\.lookupBlock/);
  assert.throws(()=>tier1Assets(root,{tier3:true},live,options),/Choose --tier0/);
  live.set("run.js",Buffer.from("unexpected"));
  assert.throws(()=>tier1Assets(root,{},live,options),/Unknown Pulmu adapter/);
  live.set("server-worker.js",Buffer.from("unexpected"));
  assert.throws(()=>tier1Assets(root,{},live,options),/Missing Pulmu page manifest/);
});

test("a live CPU launch keeps matching packs and isolates a changed compiler from another server",async t=>{
  const {root,file}=setup(t);
  const empty=Buffer.from("0061736d01000000","hex");
  const updated=Buffer.concat([empty,Buffer.from("00020141","hex")]);
  const original=Buffer.concat([empty,pulmuCompilerSection(empty)]);
  file("tests/windows-apps.html");
  file("demo/demo.js");
  file("assets/run.js","old");
  file("assets/pulmu-compiler-worker.js","old");
  file("assets/process-worker.js","old");
  const js=file("assets/server-worker.js","const pulmuManifest = {pages:{old:1}};");
  const wasm=file("assets/process.wasm",empty);
  const load=compiler=>liveCpuAssets(root,()=>compiler,()=>{});
  assert.throws(()=>load(empty),/embedded/);
  file("assets/process.wasm",Buffer.concat([original,pulmuCompilerSection(empty)]));
  assert.throws(()=>load(empty),/embedded/);
  file("assets/process.wasm",original);
  assert.throws(()=>load(Buffer.from([1])),/Invalid Pulmu compiler/);
  assert(!load(empty).has("server-worker.js"));
  const override=load(updated);
  assert.notDeepEqual(override.get("pulmu-compiler-worker.js"),load(empty).get("pulmu-compiler-worker.js"));
  const data={inputs:[],manifest:{isolated:"d3d11"}};
  for(const assets of [override,undefined]) {
    const {server,entry}=appServer(root,data,assets);
    await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
    t.after(()=>{server.closeAllConnections();server.close();});
    const url=new URL(entry,"http://127.0.0.1:"+server.address().port);
    const response=await fetch(new URL("../assets/process.wasm",url));
    assert.equal(response.headers.get("content-type"),"application/wasm");
    const module=await WebAssembly.compile(await response.arrayBuffer());
    const parts=WebAssembly.Module.customSections(module,"execute.pulmu");
    assert.equal(parts.length,1);
    assert.deepEqual(Buffer.from(parts[0]),assets?updated:empty);
    const source=await (await fetch(new URL("../assets/server-worker.js",url))).text();
    assert.equal(Function(source+"\nreturn !!pulmuManifest.pages")(),!assets);
  }
  assert.deepEqual(readFileSync(wasm),original);
  assert.equal(readFileSync(js,"utf8"),"const pulmuManifest = {pages:{old:1}};");
});

test("live CPU updates both worker prefixes and leaves host code and packaged files intact",t=>{
  const {root,file}=setup(t);
  const empty=Buffer.from("0061736d01000000","hex");
  const changed=Buffer.concat([empty,Buffer.from("00020141","hex")]);
  file("assets/process.wasm",Buffer.concat([empty,pulmuCompilerSection(empty)]));
  const old=workerStart+"const old = 1;"+workerEnd;
  const host="\nconst pulmuManifest = {pages:{old:1}};";
  const process="\n// process code";
  const server=file("assets/server-worker.js",old+host);
  const client=file("assets/process-worker.js",old+process);
  const load=compiler=>liveCpuAssets(root,()=>compiler,()=>{});
  const current=pulmuWorkerSources();
  for (const compiler of [empty,changed]) {
    const assets=load(compiler);
    const suffix=compiler===empty?"":"\ndelete pulmuManifest.pages;\n";
    assert.equal(assets.get("server-worker.js").toString(),current+host+suffix);
    assert.equal(assets.get("process-worker.js").toString(),current+process);
  }
  assert.equal(readFileSync(server,"utf8"),old+host);
  assert.equal(readFileSync(client,"utf8"),old+process);
  const marker="\ndelete pulmuManifest.pages;\n";
  for (const prefix of [current,old]) for (const count of [1,3]) {
    file("assets/server-worker.js",prefix+host+marker.repeat(count));
    for (const compiler of [empty,changed])
      assert.equal(load(compiler).get("server-worker.js").toString(),current+host+marker);
    assert.equal(readFileSync(server,"utf8"),prefix+host+marker.repeat(count));
  }
  file("assets/server-worker.js",old+host);
  file("assets/process-worker.js",current+process);
  assert(!load(empty).has("process-worker.js"));
  for (const name of ["server-worker.js","process-worker.js"]) {
    for (const broken of [workerStart,workerStart+old,old+workerEnd,"old"]) {
      file("assets/"+name,broken);
      assert.throws(()=>load(empty),/worker boundary/);
    }
    file("assets/"+name,old);
  }
});

test("a repeat launch can change a registered asset on the same origin",async t=>{
  const {root,file}=setup(t);
  file("tests/windows-apps.html");
  file("demo/demo.js");
  const name="server-worker.js",original=file("assets/"+name,"normal");
  const {server,entry,setAsset}=appServer(root,{inputs:[],manifest:{}},new Map([[name,Buffer.from("cold")]]));
  await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
  t.after(()=>{server.closeAllConnections();server.close();});
  const url=new URL("../assets/"+name,new URL(entry,"http://127.0.0.1:"+server.address().port));
  const cold=await fetch(url);
  assert.equal(cold.headers.get("cache-control"),"no-store");
  assert.equal(await cold.text(),"cold");
  assert.throws(()=>setAsset("missing",Buffer.alloc(0)),/Invalid runtime override/);
  assert.throws(()=>setAsset(name,"other"),/Invalid runtime override/);
  setAsset(name,Buffer.from("replay"));
  assert.equal(await (await fetch(url)).text(),"replay");
  assert.equal(readFileSync(original,"utf8"),"normal");
});

test("isolated Blender restricts the guest page and its workers to local assets",async t=>{
  const {root,file}=setup(t);
  file("tests/windows-apps.html");
  file("assets/process-worker.js");
  file("demo/demo.js");
  const {server,entry}=appServer(root,{inputs:[],manifest:{isolated:"opengl"}});
  await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
  t.after(()=>{server.closeAllConnections();server.close();});
  const url=new URL(entry,"http://127.0.0.1:"+server.address().port);
  for (const path of [url,new URL("../assets/process-worker.js",url)]) {
    const res=await fetch(path);
    assert.equal(res.status,200);
    const csp=res.headers.get("content-security-policy");
    assert.match(csp,/connect-src 'self';/);
    assert.match(csp,/frame-ancestors 'none';/);
    assert.match(res.headers.get("permissions-policy"),/clipboard-read=\(\)/);
    await res.arrayBuffer();
  }
});

test("loopback server only serves registered routes under its private prefix",async t=>{
  const {file,root}=setup(t);
  const exe=file("portable/SumatraPDF.exe","input");
  file("tests/windows-apps.html","page");
  file("tests/unrelated.exe");
  file("demo/ui.js"); file("assets/process.wasm");
  file("assets/pulmu-runtime-extra.bin","0123456789");
  const data=await appInputs({sumatra:exe},{});
  const {server,entry}=appServer(root,data);
  await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
  t.after(()=>{server.closeAllConnections();server.close();});
  const port=server.address().port;
  const get=(path,options={})=>new Promise((resolve,reject)=>{
    request({hostname:"127.0.0.1",port,path,...options},res=>{
      const chunks=[];
      res.on("data",chunk=>chunks.push(chunk));
      res.on("end",()=>resolve({status:res.statusCode,body:Buffer.concat(chunks).toString(),headers:res.headers}));
    }).on("error",reject).end();
  });
  const base=entry.slice(0,entry.indexOf("tests/"));
  const page=await get(entry);
  assert.equal(page.body,"page");
  assert.equal(page.headers["cross-origin-opener-policy"],"same-origin");
  assert.equal(page.headers["cross-origin-embedder-policy"],"require-corp");
  assert.equal((await get(base+"demo/ui.js")).headers["content-type"],"text/javascript");
  assert.equal((await get(base+"assets/process.wasm")).headers["content-type"],"application/wasm");
  const pack=base+"assets/pulmu-runtime-extra.bin";
  const partial=await get(pack,{headers:{Range:"bytes=2-5"}});
  assert.equal(partial.status,206);
  assert.equal(partial.body,"2345");
  assert.equal(partial.headers["content-range"],"bytes 2-5/10");
  assert.equal(partial.headers["content-length"],"4");
  assert.equal(partial.headers["cross-origin-resource-policy"],"same-origin");
  for (const Range of ["bytes=9-999","bytes=9-1","bytes=-5","bytes=0-1,3-4"]) {
    const whole=await get(pack,{headers:{Range}});
    assert.equal(whole.status,200);
    assert.equal(whole.body,"0123456789");
  }
  assert.equal((await get(base+"tests/app-inputs/0",{headers:{Range:"bytes=0-2"}})).body,"input");
  assert.equal((await get(base+"tests/app-inputs/0")).body,"input");
  for (const route of ["tests/unrelated.exe","tests/app-inputs/-1","tests/app-inputs/00",
    "tests/app-inputs/0?path=other","assets/../portable/SumatraPDF.exe","demo/%2e%2e/tests/unrelated.exe"])
    assert.equal((await get(base+route)).status,404);
  assert.equal((await get("/tests/app-inputs")).status,404);
  assert.equal((await get(entry,{headers:{host:"example.org"}})).status,404);
  assert.equal((await get(entry,{method:"POST"})).status,404);
  const target=file("other/SumatraPDF.exe","unrelated");
  unlinkSync(exe);
  rmSync(dirname(exe),{recursive:true});
  symlinkSync(dirname(target),dirname(exe),process.platform==="win32"?"junction":"dir");
  try {assert.equal((await get(base+"tests/app-inputs/0")).status,404);}
  finally {unlinkSync(dirname(exe));}
});
