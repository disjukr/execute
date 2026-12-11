import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { readText } from "../../build-tools.js";

// Wine has no ELS engine. Build compact character profiles from the pinned
// translations. Only counts and language identifiers go into the guest DLL.
export function writeLanguageProfiles(wine, work) {
  const languages = "ar bg cs da de el en es fa fi fr he hi hr hu it ja ko lt nl pl pt_BR ro ru sk sv th tr uk zh_CN zh_TW".split(" ");
  const features = new Map();
  for (const [id, language] of languages.entries()) {
    const po = readText(join(wine, "po", language + ".po"));
    const counts = new Map();
    for (const [, value] of po.matchAll(/^msgstr "([^"\\]+)"$/gm)) {
      for (const word of value.toLowerCase().match(/\p{L}+/gu) ?? []) {
        let prev = 0, older = 0;
        for (let i = 0; i <= word.length; ++i) {
          const code = i === word.length ? 0 : word.charCodeAt(i);
          if (prev) {
            const key = ((prev * 65536 + code) ^ Math.imul(older, 0x9e3779b1)) >>> 0;
            counts.set(key, (counts.get(key) ?? 0) + 1);
          }
          older = prev;
          prev = code;
        }
      }
    }
    const ranked = [...counts].sort((a,b) => b[1] - a[1]).slice(0, 1800);
    if (!ranked.length) throw Error("Empty ELS language profile " + language);
    for (const [rank, [pair]] of ranked.entries()) {
      if (!features.has(pair)) features.set(pair, []);
      features.get(pair).push([id, Math.round(32 * Math.log(1 + 1800 / (rank + 1)))]);
    }
  }
  const scores = [], keys = [];
  for (const [pair, weights] of [...features].sort((a,b) => a[0] - b[0])) {
    keys.push("{" + pair + "u," + scores.length + "," + weights.length + "}");
    scores.push(...weights.map(([id, weight]) => "{" + id + "," + weight + "}"));
  }
  if (scores.length > 65535) throw Error("ELS profile index overflow");
  writeFileSync(join(work, "language-profiles.inc"), [
    "static const WCHAR *const languages[]={" + languages.map(tag => 'L"' + tag.replace("_","-") + '"').join(",") + "};",
    "static const struct feature features[]={" + keys.join(",\n") + "};",
    "static const struct score scores[]={" + scores.join(",\n") + "};",
  ].join("\n"));
}
