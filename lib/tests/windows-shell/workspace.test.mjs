import assert from "node:assert/strict";
import test from "node:test";
import { memoryFileSystem } from "../../browser/file-system.ts";
import { Workspace } from "../../browser/shell/workspace.ts";
import { matchFilter } from "../../browser/shell/names.js";
import { FOS, selectPaths } from "../../browser/shell/selection.ts";

const root = "C:\\Work", signal = new AbortController().signal;
function fixture() {
  const fs = memoryFileSystem({
    "C:\\Work\\One.txt": new Uint8Array([42]),
    "C:\\Work\\Two words.TXT": new Uint8Array([15]),
    "C:\\Work\\Sub\\Three": new Uint8Array(),
    "C:\\Work2\\outside.txt": new Uint8Array([77]),
    "D:\\Other.txt": new Uint8Array(),
  }, {watchChanges:true, trackTimes:true});
  const workspace = new Workspace(fs, {root});
  const request = {mode:"open", options:0, owner:0, filters:[
    {name:"Text", pattern:"*.txt; *.log"}, {name:"CSV", pattern:"*.csv"}
  ], filterIndex:1};
  const pick = (text, options = {}, input = {}) =>
    selectPaths(workspace, {...request, ...options}, {folder:root, text, index:1, ...input}, signal);
  return {fs, workspace, pick};
}

test("root intersections, guest file links and directory listings stay scoped", async () => {
  const {fs, workspace, pick} = fixture();
  assert.equal(await workspace.start("D:\\"), root);
  assert.deepEqual(await workspace.roots(), [root]);
  assert.equal(workspace.up(root), undefined);
  assert.deepEqual(workspace.ancestors(root + "\\Sub"), [root, root + "\\Sub"]);
  assert.equal(new Workspace(fs, {root}, "C:\\").root, root);
  assert.equal(new Workspace(fs, {root}, root + "\\Sub").root, root + "\\Sub");
  assert.throws(() => new Workspace(fs, {root}, "C:\\Work2"), {code:"outside"});
  assert.deepEqual(await new Workspace(fs).roots(), ["C:\\", "D:\\"]);
  assert.equal(fs.createFileLink(root + "\\link.txt", "..\\Work2\\outside.txt"), "created");
  for (const path of ["..\\Work2\\outside.txt", "D:\\Other.txt", "link.txt"]) {
    await assert.rejects(pick(path), {code:"outside"});
  }
  for (const path of ["NUL.txt", "COM1", "a:b", "\\\\?\\C:\\Work", "foo.", "a.txt:stream"])
    await assert.rejects(pick(path), {code:"invalid"});
  const original = fs.listDirectory;
  fs.listDirectory = folder => [...original(folder), "..", "Sub\\Three", "ONE.TXT", "nonexistent"];
  assert.deepEqual((await workspace.list(root, signal)).map(e => e.name), ["One.txt", "Two words.TXT", "Sub"]);
  await assert.rejects(workspace.list(root, AbortSignal.abort()), {name:"AbortError"});
});

test("Open, folder picking, typed lists and strict filter changes", async () => {
  const {pick} = fixture();
  assert.deepEqual(await pick("One"), {kind:"selected", path:root+"\\One.txt"});
  assert.deepEqual(await pick("Sub"), {kind:"navigate", path:root+"\\Sub"});
  assert.deepEqual(await pick("", {options:FOS.pickFolders}), {kind:"selected", path:root});
  assert.deepEqual(await pick("*.log"), {kind:"filter", pattern:"*.log"});
  assert.ok(matchFilter("THREE", "*.*") && matchFilter("test.log", "A*; T?st.LOG"));
  assert.deepEqual(await pick('"One.txt" "Two words.TXT"', {options:FOS.allowMultiSelect}),
    {kind:"selected", path:root+"\\One.txt", additionalPaths:[root+"\\Two words.TXT"]});
  await assert.rejects(pick('"One.txt" "Sub\\Three"', {options:FOS.allowMultiSelect}), {code:"differentFolders"});
  await assert.rejects(pick("One.txt", {options:FOS.strictFileTypes}, {index:2}), {code:"fileType"});
  await assert.rejects(pick("One.txt", {options:FOS.pickFolders}), {code:"chooseFolder"});
});

test("Save As confirms the final path and never creates files during validation", async () => {
  const {fs, pick} = fixture();
  const save = {mode:"save", options:FOS.noReadOnlyReturn|FOS.overwritePrompt, defaultExtension:"txt"};
  const path = root+"\\One.txt";
  assert.deepEqual(await pick("One", save), {kind:"overwrite", path});
  assert.deepEqual(await pick("One", save, {confirmed:path}),
    {kind:"selected", path, writable:true, overwriteConfirmed:true});
  assert.deepEqual(await pick("Two words", save, {confirmed:path}), {kind:"overwrite", path:root+"\\Two words.txt"});
  assert.deepEqual(await pick("export", save, {index:2}),
    {kind:"selected", path:root+"\\export.csv", filterIndex:2, writable:true});
  assert.equal(fs.stat(root+"\\export.csv"), undefined);
  assert.deepEqual(fs.readFile(path), new Uint8Array([42]));
  fs.setFileAttributes(path, 1);
  await assert.rejects(pick("One", save), {code:"denied"});
  delete fs.canWriteFile;
  await assert.rejects(pick("new", save), {code:"denied"});
});

test("copying a file creates a new identity and never replaces a destination", () => {
  const {fs} = fixture();
  const from = root+"\\One.txt", to = root+"\\Sub\\Copy.txt";
  assert.equal(fs.copyFile(from, to), "moved");
  assert.notEqual(fs.fileIdentity(from),fs.fileIdentity(to));
  assert.deepEqual(fs.readFile(to),fs.readFile(from));
  fs.writeFile(to,new Uint8Array([1]));
  assert.equal(fs.copyFile(from,to),"exists");
  assert.deepEqual(fs.readFile(to),new Uint8Array([1]));
  assert.equal(fs.copyFile(from,root+"\\Missing\\New.txt"),"missingParent");
});

test("folder moves keep file identity, relative links, metadata and directory notifications", async () => {
  const {fs, workspace} = fixture();
  const controller = new AbortController();
  const events = await fs.watchDirectory(root, {signal:controller.signal});
  const source = root+"\\Sub", file = source+"\\Three", id = fs.fileIdentity(file);
  fs.createFileLink(source+"\\alias", "Three");
  fs.createHardLink(root+"\\hard", file);
  fs.setFileAttributes(source, 2);
  assert.equal(fs.moveDirectory(source, source+"\\nested"), "denied");
  assert.equal(fs.moveDirectory(source, "D:\\Other"), "notSameDevice");
  const target = await workspace.rename(await workspace.item(source), "New");
  assert.equal(fs.stat(source), undefined);
  assert.equal(fs.stat(target).attributes, 2);
  assert.equal(fs.fileIdentity(target+"\\Three"), id);
  assert.equal(fs.fileIdentity(root+"\\hard"), id);
  assert.equal(fs.readFile(target+"\\alias"), fs.readFile(root+"\\hard"));
  await assert.rejects(workspace.remove(await workspace.item(target)), {code:"notEmpty"});
  for await (const event of events) {
    if (event.kind !== "renamed") continue;
    assert.deepEqual(event, {kind:"renamed", from:source, to:target, entryKind:"directory"});
    break;
  }
  controller.abort();
});
