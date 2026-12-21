// @ts-check
// Used by both the Solid desktop and the stand-alone picker fixture.
const badLeaf = /[\\/:*?"<>|\x00-\x1f]|[. ]$|^(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³]|conin\$|conout\$)(?:[ .]|$)/i;
/** @param {unknown} part @returns {part is string} */
export const validLeaf = part => typeof part === "string" && !!part && !badLeaf.test(part);

/** @param {string} name @param {string} pattern */
export function matchFilter(name,pattern) {
  const folded=name.toLowerCase();
  for (const entry of pattern.split(";")) {
    const spec=entry.trim().toLowerCase();
    if (spec==="*.*") return true;
    // A predictable wildcard scan; don't turn guest text into a regexp.
    let i=0,j=0,star=-1,retry=0;
    while (i<folded.length) {
      if (spec[j]==="*") { star=++j;retry=i;continue; }
      if (spec[j]==="?" || spec[j]===folded[i]) { ++j;++i;continue; }
      if (star<0) break;
      j=star;i=++retry;
    }
    if (i!==folded.length) continue;
    while (spec[j]==="*") ++j;
    if (j===spec.length) return true;
  }
  return false;
}
