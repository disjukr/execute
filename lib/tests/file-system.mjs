import assert from "node:assert/strict";
import { test } from "node:test";
import { memoryFileSystem } from "../browser/file-system.ts";

test("lists immediate memory file system entries with their original spelling", () => {
  const contents = new Uint8Array([1]);
  const fs = memoryFileSystem({
    "C:/Folder/Sub/Hidden.txt": contents,
    "C:/folder/File.TXT": contents,
    "C:/FolderExtra/Other.txt": contents,
  });
  assert.deepEqual(fs.listDirectory("c:/FOLDER")?.sort(), ["File.TXT", "Sub"]);
  assert.deepEqual(fs.listDirectory("c:/")?.sort(), ["Folder", "FolderExtra"]);
  assert.equal(fs.listDirectory("C:/Folder/File.txt"), undefined);
  assert.equal(fs.listDirectory("C:/Folder/Missing"), undefined);

  assert.equal(fs.createDirectory("c:/folder/Empty"), "created");
  assert.deepEqual(fs.listDirectory("c:/folder/empty"), []);
  assert.equal(fs.createHardLink("c:/folder/Alias", "c:/folder/file.txt"), "created");
  assert.equal(fs.createFileLink("c:/folder/Dangling", "absent"), "created");
  assert.equal(fs.moveFile("c:/folder/file.txt", "c:/folder/FILE.txt", false), "moved");
  assert.deepEqual(fs.listDirectory("c:/folder")?.sort(), ["Alias", "Dangling", "Empty", "FILE.txt", "Sub"]);
  assert.equal(fs.moveFile("c:/folder/file.txt", "c:/folder/empty/Moved.txt", false), "moved");
  assert.deepEqual(fs.listDirectory("c:/folder/empty"), ["Moved.txt"]);
  assert.equal(fs.deleteFile("c:/folder/dangling"), "deleted");
  assert.equal(fs.deleteFile("c:/folder/empty/moved.txt"), "deleted");
  assert.equal(fs.removeDirectory("c:/folder/empty"), "removed");
  assert.deepEqual(fs.listDirectory("c:/folder")?.sort(), ["Alias", "Sub"]);
});
