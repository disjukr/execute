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
