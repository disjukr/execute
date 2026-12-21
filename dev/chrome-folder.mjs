// SPDX-License-Identifier: GPL-2.0-or-later
import {lstatSync, readFileSync, readdirSync} from "node:fs";
import {basename, join, resolve} from "node:path";
import {validLeaf} from "../lib/browser/shell/names.js";

// Only an explicit command-line choice can populate the guest desktop.
// Retain bytes, not host paths, so a later replacement cannot redirect a
// guest read. The loopback server never accepts a filesystem path.
export function snapshotChromeFolders(inputs) {
  const files=[],directories=[],seen=new Set();
  function visit(source,parent) {
    const name=basename(source),path=parent+"\\"+name;
    if (!validLeaf(name)) throw Error("Invalid guest name: "+name);
    if (seen.has(path.toLowerCase())) throw Error("Duplicate guest path: "+path);
    seen.add(path.toLowerCase());
    const info=lstatSync(source);
    if (info.isDirectory()) {
      directories.push(path);
      for (const child of readdirSync(source)) visit(join(source,child),path);
    } else if (info.isFile()) files.push({path,bytes:readFileSync(source)});
    else throw Error("Cannot include a link or special file: "+source);
  }
  for (const input of inputs) {
    if (!input || !lstatSync(resolve(input)).isDirectory()) throw Error("Expected a folder: "+input);
    visit(resolve(input),"C:\\Users\\User\\Desktop");
  }
  return {files,directories};
}
