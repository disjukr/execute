import assert from "node:assert/strict";
import test from "node:test";
import { menuHandlers } from "../../browser/shell/extensions.ts";

const folder = "C:\\Test files";
const path = name => folder + "\\" + name;
const id = n => "{D4909FE" + n + "-A15E-4E2C-9802-6511179213F4}";
function selection(...names) {
  return {folder,extended:true,items:names.map(name => ({name,path:path(name),
    kind:name === "Folder" ? "directory" : "file"}))};
}

function classes(view, batch = false) {
  const values = new Map(), keys = new Map();
  function write(path, value, name = "") {
    values.set(path + ":" + name,{type:1,bytes:Buffer.from(value+"\0","utf16le")});
    keys.set(path,[]);
  }
  function register(type, clsid, name=clsid) {
    keys.set(type,[]);
    const parent = type + "\\shellex\\ContextMenuHandlers";
    keys.set(parent, [...keys.get(parent) ?? [],{name}]);
    if (name !== clsid) write(parent + "\\" + name,clsid);
  }
  write(".txt","Test.Text");
  write(".txt","text","PerceivedType");
  register("Test.Text",id(1),"Inspect");
  register(".txt",id(1).toLowerCase());
  register(".txt","unsupported","New");
  register(".txt",id(7),"a\\b");
  register("SystemFileAssociations\\.txt",id(2));
  register("SystemFileAssociations\\text",id(3),"Edit");
  register("*",id(4));
  register("AllFilesystemObjects",id(5));
  register("Directory",id(6));
  register("Directory\\Background",id(7));
  const key = k => {
    assert.equal(k.hive,"HKEY_CLASSES_ROOT");
    assert.equal(k.view,view);
    return keys.get(k.path);
  };
  return {
    hasKey:k => !!key(k),
    readValue:(k,name) => values.get(k.path + ":" + name),
    ...(batch ? {enumerateKeys:(k,i,n) => key(k).slice(i,i+Math.min(n,2))} :
      {enumerateKey:(k,i) => key(k)[i]}),
  };
}

test("Explorer resolves ProgID, extension, perceived type and common handlers once per selection", async () => {
  for (const view of [32,64]) {
    const registry = classes(view,view === 64);
    const handlers = (...names) => menuHandlers(registry,view,selection(...names),new AbortController().signal);
    assert.deepEqual(await handlers("a.txt","two words.TXT"), [
      folder,"Test.Text","1",...([1,2,3,4,5].map(id)),"--",path("a.txt"),path("two words.TXT")]);
    assert.deepEqual(await handlers("a.txt","b.md"),
      [folder,"*","1",id(4),id(5),"--",path("a.txt"),path("b.md")]);
    assert.deepEqual(await handlers("Folder","a.txt"),
      [folder,"AllFilesystemObjects","1",id(5),"--",path("Folder"),path("a.txt")]);
    assert.deepEqual(await handlers("Folder"),[folder,"Directory","1",id(6),id(5),"--",path("Folder")]);
    assert.deepEqual(await handlers(),[folder,"Directory\\Background","1",id(7),"--"]);
  }
});

test("Missing registry capabilities and aborted lookups do not produce a menu launch", async () => {
  const controller = new AbortController(), {signal} = controller;
  const handlers = registry => menuHandlers(registry,64,selection("file.txt"),signal);
  assert.equal(await handlers({}),undefined);
  assert.equal(await handlers({hasKey:()=>false,enumerateKey:assert.fail}),undefined);
  const registry = classes(64);
  registry.enumerateKey = () => { controller.abort(); return {name:id(1)}; };
  await assert.rejects(handlers(registry),{name:"AbortError"});
  await assert.rejects(handlers({hasKey:assert.fail,enumerateKey:assert.fail}),{name:"AbortError"});
});
