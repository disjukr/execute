// SPDX-License-Identifier: MIT
import {join} from "node:path";
import {writeFileSync} from "node:fs";
import {indexOf,readText} from "../../build-tools.js";

// Keep Wine's stream implementations, including memory ownership and the
// independent cursor on a stream region. The guest has no CS debug records.
export function prepareWicStream(wine,work) {
  const text=readText(join(wine,"dlls/windowscodecs/stream.c"));
  const stream=text.slice(indexOf(text,"typedef struct StreamOnMemory"))
    .replace(/^.*lock\.DebugInfo->Spare.*$/gm,"")
    .replaceAll("InitializeCriticalSectionEx(&pObject->lock, 0, RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO);",
      "InitializeCriticalSection(&pObject->lock);")
    .replace("SHCreateStreamOnFileW(wzFileName, dwMode, &stream)",
      "SHCreateStreamOnFileEx(wzFileName, dwMode, FILE_ATTRIBUTE_NORMAL, FALSE, NULL, &stream)");
  writeFileSync(join(work,"wine-wic-stream.inc"),stream);
}
