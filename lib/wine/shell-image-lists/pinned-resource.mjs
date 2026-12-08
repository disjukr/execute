import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { join } from "node:path";

export function pinnedDocumentHeader(wine) {
  const bytes=readFileSync(join(wine,"dlls/shell32/resources/document.ico"));
  const expected="c25905f5440ac0b69f281384d4981815f9465e0091fbfd242ea90879731f0aba";
  if (createHash("sha256").update(bytes).digest("hex")!==expected)
    throw Error("Wine Shell document art no longer matches the verified icon format and pixels");
  return "static const unsigned char wine_document_ico[]={"+Array.from(bytes).join(",")+"};\n";
}

// Exact Wine pin 6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987. The resource
// definitions as well as both bytestrings form the immutable build identity.
export const stockFolders=Object.freeze([
  Object.freeze({id:4,symbol:"IDI_SHELL_FOLDER",file:"folder",
    sha:"7ed5713b0fe491f84f1b599e4dde0fb55a787e0a7d753ff8f86a5051894cc1b9"}),
  Object.freeze({id:5,symbol:"IDI_SHELL_FOLDER_OPEN",file:"folder_open",
    sha:"3e5d137fb21e31176ee0f274f7be83a940ec2316bbcc85f8df9aea1c5caf95f3"}),
]);

export function readPinnedStockFolder(wine,{id,symbol,file,sha}) {
  const here=join(wine,"dlls/shell32");
  const defines=readFileSync(join(here,"shresdef.h"),"utf8").split(/\r?\n/);
  const resources=readFileSync(join(here,"shell32.rc"),"utf8").split(/\r?\n/);
  if (!defines.some(line=>line.trim().split(/\s+/).join(" ")===`#define ${symbol} ${id}`) ||
      !resources.some(line=>line.trim().split(/\s+/).join(" ")===`${symbol} ICON resources/${file}.ico`))
    throw Error("Pinned Wine stock folder resource IDs no longer match");
  const bytes=readFileSync(join(here,`resources/${file}.ico`));
  if (createHash("sha256").update(bytes).digest("hex")!==sha)
    throw Error("Pinned Wine stock folder art changed");
  return bytes;
}

export function pinnedStockFolderHeader(wine) {
  return stockFolders.map(spec=>
    `static const BYTE wine_stock_folder_${spec.id}[]={${Array.from(readPinnedStockFolder(wine,spec)).join(",")}};\n`).join("");
}
