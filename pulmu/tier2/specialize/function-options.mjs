// SPDX-License-Identifier: MIT

// A larger graph can reuse each preceding version when proof fails.
export const pulmuCyclePasses = Object.freeze(["spine", "fork", "checked", "deferred", "deep", "complete", "reuse", "offset", "translations", "resident", "comparisons", "stamps", "pinned", "publish", "fields", "regions", "writes", "feasible", "restore", "ranges", "continuation"]);

// Bits 24..31 of the compiler request. The broker, caller and code
// generator must agree on which graph is valid for the selected layout.
export function pulmuFunctionBits(mode, hotPath, callLoop, page=false) {
  if (!mode) return 0;
  const count=typeof mode==="string" && mode.startsWith("count-");
  const emit=count ? 2 : 1;
  switch (count ? mode.slice(6) : mode) {
    case true: return hotPath || page ? 1 : 0;
    case "count": return !count && (hotPath || page) ? 2 : 0;
    case "loop": return hotPath ? 4 | emit : 0;
    case "local": return hotPath ? 8 | 4 | emit : 0;
    case "retry": return hotPath ? 16 | 8 | 4 | emit : 0;
    default: {
      // Verified calls have cumulative edge budgets even before
      // branch samples justify selecting a weighted path.
      const i=pulmuCyclePasses.indexOf(count ? mode.slice(6) : mode);
      // State 2 consumes the loop's own pages. Its unused page bit
      // extends the pass index above the three high request bits.
      // The next seven passes use the nonzero high bits with an
      // otherwise unused combination of page and state.
      if (i>=16) return (callLoop || hotPath) && i<23 ? ((i-15)<<5) | emit : 0;
      const region=hotPath && pulmuCyclePasses[i]==="regions";
      return (callLoop || region) && i>=0 ? ((i & 7) << 5) | ((i & 8) >> 1) | 16 | emit : 0;
    }
  }
}
