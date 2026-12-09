import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";

export const directHeapCase = "kernelbase-heap-allocation";
export const apiSetHeapCase = "api-set-heap-allocation";
export const heapCasesFile = "kernelbase-heap-allocation-cases.json";

export function builtHeapCases(directory) {
  const file = join(directory, heapCasesFile);
  if (!existsSync(file)) return [directHeapCase, apiSetHeapCase]; // Earlier fixture builds.
  const selected = JSON.parse(readFileSync(file, "utf8"));
  if (!Array.isArray(selected) || selected[0] !== directHeapCase ||
      !(selected.length === 1 || (selected.length === 2 && selected[1] === apiSetHeapCase))) {
    throw new Error("Invalid heap allocation fixture list in " + file);
  }
  if (selected.length === 1) {
    console.log("SKIP api-set-heap-allocation (excluded at build time)");
  }
  return selected;
}
