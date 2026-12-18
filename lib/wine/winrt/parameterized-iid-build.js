import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export const parameterizedIidExports = {
  RoGetParameterizedTypeInstanceIID: 5,
  RoParameterizedTypeExtraGetTypeSignature: 1,
  RoFreeParameterizedTypeExtra: 1,
};

// WinRT uses RFC 4122 version 5 UUIDs. Keep Wine's SHA-1 code local
// to the PE of the calling architecture, including inside WoW64.
export function writeIidHash(wine, work) {
  const source = readText(join(wine, "dlls/ntdll/crypt.c"));
  const end = indexOf(source, "\n}", indexOf(source, "void WINAPI A_SHAFinal(")) + 2;
  writeFileSync(join(work, "wine-iid-hash.inc"),
    source.slice(0, indexOf(source, "#include")) +
    source.slice(indexOf(source, "/* SHA1 algorithm"), end)
      .replaceAll("void WINAPI A_SHA", "static void WINAPI A_SHA") + "\n");
}
