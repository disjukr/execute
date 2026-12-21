import assert from "node:assert/strict";
import test from "node:test";
import { memoryFileSystem } from "../../browser/file-system.ts";
import { Workspace } from "../../browser/shell/workspace.ts";
import { folderPlaces } from "../../browser/shell/places.ts";

const signal = new AbortController().signal;
const fs = memoryFileSystem({
  "C:\\Work\\Desktop\\item.txt":new Uint8Array(),
  "C:\\Work\\Images\\photo.png":new Uint8Array(),
  "C:\\Work\\Downloads\\file.txt":new Uint8Array(),
  "C:\\Work\\Music":new Uint8Array(),
  "D:\\Redirected\\file.doc":new Uint8Array(),
});
const registry = {
  hasKey: key => key.hive === "HKEY_CURRENT_USER" && key.view === 64,
  readValue({path},name) {
    const value = path === "Volatile Environment" ? name === "USERPROFILE" && "C:\\Work" :
      path.endsWith("\\User Shell Folders") && ({
        "My Pictures":"%UserProfile%\\Images",
        Personal:"D:\\Redirected",
        "My Video":"C:\\WORK\\IMAGES"
      })[name];
    if (value) return {type:value.startsWith("%") ? 2 : 1,bytes:Buffer.from(value + "\0","utf16le")};
  },
};

test("Known folder shortcuts use the guest profile and redirects without changing path identity", async () => {
  assert.deepEqual(await folderPlaces(new Workspace(fs),registry,true,signal), [
    {icon:"desktop",title:"바탕 화면",path:"C:\\Work\\Desktop"},
    {icon:"downloads",title:"다운로드",path:"C:\\Work\\Downloads"},
    {icon:"documents",title:"문서",path:"D:\\Redirected"},
    {icon:"pictures",title:"사진",path:"C:\\Work\\Images"},
  ]);
});

test("The dialog root applies before looking up a redirected folder", async () => {
  const visits = [];
  const scoped = new Workspace({...fs,stat(path) { visits.push(path); return fs.stat(path); }},
    {root:"C:\\Work"},"C:\\Work\\Downloads");
  const entries = await folderPlaces(scoped,registry,false,signal);
  assert.deepEqual(entries,[{icon:"downloads",title:"Downloads",path:"C:\\Work\\Downloads"}]);
  assert.deepEqual(visits,["C:\\Work\\Downloads"]);
  assert.deepEqual(await folderPlaces(scoped,{hasKey:() => false,readValue:assert.fail},true,signal),[]);
  await assert.rejects(folderPlaces(scoped,registry,true,AbortSignal.abort()),{name:"AbortError"});
});
