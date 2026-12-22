// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {mkdirSync, mkdtempSync, rmSync, symlinkSync, writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {createInterface} from "node:readline";
import {test} from "node:test";
import {snapshotChromeFolders} from "./chrome-folder.mjs";

test("a folder snapshot rejects duplicate roots and links out of the selection", t => {
  const dir=mkdtempSync(join(tmpdir(),"execute-folder-"));
  t.after(()=>rmSync(dir,{recursive:true,force:true}));
  const folder=join(dir,"games");
  mkdirSync(folder);
  assert.throws(()=>snapshotChromeFolders([folder,folder]),/Duplicate guest path/);
  mkdirSync(join(dir,"private"));
  symlinkSync(join(dir,"private"),join(folder,"outside"),"junction");
  assert.throws(()=>snapshotChromeFolders([folder]),/link or special file/);
});

for (const [mode,options,url,publicWeb,pulmu] of [
  ["web",[],"https://duckduckgo.com/",true],
  ["custom page",["--url","https://example.org/"],"https://example.org/",true],
  ["offline",["--offline"],"http://execute.test:8080/",false],
  ["compiler opt-out",["--offline","--no-pulmu"],"http://execute.test:8080/",false,false],
  ["explicit compiler",["--offline","--pulmu"],"http://execute.test:8080/",false,true],
  ["compiler trace",["--offline","--trace-pulmu"],"http://execute.test:8080/",false],
  ["guest folder",["--offline"],"http://execute.test:8080/",false],
  ["WebCodecs",["--webcodecs"],"file:///C:/Test/page.html",false],
  ["CPU",["--offline","--disable-gpu"],"http://execute.test:8080/",false],
]) test("serve a private Chrome desktop without launching a host browser, "+mode, {timeout:15000}, async t => {
  const dir=mkdtempSync(join(tmpdir(),"execute-serve-"));
  const version="1.2.3.4";
  const exe=join(dir,"chrome.exe");
  // Only the PE signature, AMD64 machine and fixed file version are read.
  const pe=Buffer.alloc(128);
  pe.write("MZ");
  pe.writeUInt32LE(64,60);
  pe.write("PE",64);
  pe.writeUInt16LE(0x8664,68);
  pe.write("bd04effe000001000200010004000300",96,"hex");
  writeFileSync(exe,pe);
  for (const folder of ["Fonts","assets/d3d11","assets/directwrite","demo","tests",version+"/Locales"])
    mkdirSync(join(dir,folder),{recursive:true});
  for (const file of ["chrome_elf.dll","chrome.dll","chrome_wer.dll","icudtl.dat","v8_context_snapshot.bin",
    "resources.pak","chrome_100_percent.pak","chrome_200_percent.pak","Locales/en-US.pak",
    "Locales/ko.pak","d3dcompiler_47.dll",version+".manifest"]) writeFileSync(join(dir,version,file),"");
  writeFileSync(join(dir,"Fonts/malgun.ttf"),"font");
  if (mode==="guest folder") writeFileSync(join(dir,"Fonts/msgothic.ttc"),"collection");
  writeFileSync(join(dir,"tests/windows-chrome.html"),"desktop");
  writeFileSync(join(dir,"private.txt"),"unrelated");
  const folder=join(dir,"테스트");
  if (mode==="guest folder") {
    mkdirSync(join(folder,"empty"),{recursive:true});
    writeFileSync(join(folder,"old.txt"),"initial");
    options.push("--folder",folder);
  }
  const child=spawn(process.execPath,[join(import.meta.dirname,"windows-chrome.mjs"),
    "--serve","--chrome",exe,"--runtime",dir,"--lang","ko",...options],{
    windowsHide:true, env:{...process.env,WINDIR:dir,CHROME:join(dir,"no-browser")},
    stdio:["ignore","pipe","inherit"],
  });
  const closed=once(child,"close");
  t.after(async () => {
    child.kill();
    await closed;
    rmSync(dir,{recursive:true,force:true});
  });
  let entry;
  for await (const line of createInterface({input:child.stdout})) {
    if (line.startsWith("http://")) { entry=new URL(line); break; }
  }
  assert.equal(entry?.hostname,"127.0.0.1");
  assert.equal(entry.hash,mode==="compiler trace" ? "#trace-pulmu" : "");
  const page=await fetch(entry);
  assert.equal(await page.text(),"desktop");
  assert.equal(page.headers.get("cross-origin-opener-policy"),"same-origin");
  assert.equal(page.headers.get("cross-origin-embedder-policy"),"require-corp");
  const manifest=await (await fetch(new URL("chrome-inputs",entry))).json();
  assert.equal(manifest.interactive,true);
  assert.equal(manifest.desktop,true);
  assert.equal(manifest.graphics,mode==="CPU" ? "disabled" : "d3d11");
  assert.equal(manifest.files.some(f=>f.path.endsWith("d3dcompiler_47.dll")),mode!=="CPU");
  assert.equal(manifest.files.some(f=>f.path.endsWith("vk_swiftshader.dll")),false);
  assert.equal(manifest.publicWeb,publicWeb);
  assert.equal(manifest.pulmu,pulmu);
  assert.equal(manifest.version,version);
  assert.equal(manifest.lang,"ko");
  assert.equal(manifest.fonts["malgun.ttf"],"Malgun Gothic");
  assert.equal(manifest.fonts["msgothic.ttc"],mode==="guest folder" ? "MS Gothic & MS UI Gothic & MS PGothic" : undefined);
  assert.deepEqual(manifest.sites,[]);
  assert.equal(manifest.url,url);
  if (mode==="guest folder") {
    const base="C:\\Users\\User\\Desktop\\테스트";
    assert.deepEqual(manifest.directories,[base,base+"\\empty"]);
    const index=manifest.files.findIndex(f=>f.path===base+"\\old.txt");
    assert.equal(manifest.files[index]?.size,7);
    assert.ok(!JSON.stringify(manifest).includes("execute-serve-"));
    writeFileSync(join(folder,"old.txt"),"changed");
    const copy=await fetch(new URL("chrome-inputs/"+index,entry));
    assert.equal(await copy.text(),"initial");
  } else assert.deepEqual(manifest.directories,[]);
  if (mode==="WebCodecs") {
    const index=manifest.files.findIndex(f=>f.path==="C:\\Test\\page.html");
    assert.ok(index>=0);
    const fixture=await (await fetch(new URL("chrome-inputs/"+index,entry))).text();
    assert.match(fixture,/new VideoEncoder/);
    assert.match(fixture,/new VideoDecoder/);
    assert.match(fixture,/av01\.0\.05M\.08/);
    assert.match(fixture,/prefer-hardware/);
  }
  // A cross-origin caller cannot use a leaked peer route.
  const peer=new URL("peer/resolve/example.org",entry);
  assert.equal((await fetch(peer,{method:"POST",headers:{origin:"https://example.org"}})).status,404);
  assert.equal((await fetch(new URL("/tests/chrome-inputs",entry))).status,404);
  assert.equal((await fetch(new URL("../private.txt",entry))).status,404);
});
