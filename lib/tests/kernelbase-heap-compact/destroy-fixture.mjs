// Private test variant: call the genuine pinned Wine destructor without
// publishing an additional NTDLL/KERNELBASE export or changing the normal build.
import { registerHooks } from "node:module";

const generator = new URL("../../wine/ntdll/guest-build.js", import.meta.url).href;
const marker = '  writeFileSync(heap, heapSource.slice(0, queryStart) +';
const append = '    heapSource.slice(querySwitch));';
const invoke = `    if ((ULONG)info_class == 0x45584344)
    {
        if (!handle || handle == process_heap || size_in || info || size_out)
            return STATUS_INVALID_PARAMETER;
        return RtlDestroyHeap(handle) ? STATUS_INVALID_HANDLE : STATUS_SUCCESS;
    }
`;
registerHooks({
  load(url, context, nextLoad) {
    const loaded = nextLoad(url, context);
    if (url !== generator) return loaded;
    const source = typeof loaded.source === "string" ? loaded.source : Buffer.from(loaded.source).toString();
    if (source.split(marker).length !== 2 || source.split(append).length !== 2)
      throw Error("HeapCompact destructor fixture generator anchors drifted");
    return {
      ...loaded,
      source: source.replace(append, () => "    " + JSON.stringify(invoke) + " +\n" + append),
    };
  },
});
