// Private test variant: call the genuine pinned Wine destructor without
// publishing an additional NTDLL/KERNELBASE export or changing the normal build.
import { registerHooks } from "node:module";

const generator = new URL("../../wine/ntdll/guest-build.js", import.meta.url).href;
const heapInput = '  const heapSource = readText(join(dll, "heap.c"));';
const debug = 'DbgPrint( "Attempt to destroy an invalid heap\\n" );';
const syncAnchor = 'functions(join(dll, "sync.c"), ["RtlpWaitForCriticalSection", "RtlpUnWaitCriticalSection"]);';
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
    if (source.split(syncAnchor).length !== 2 || source.split(heapInput).length !== 2 || source.split(marker).length !== 2 || source.split(append).length !== 2)
      throw Error("HeapCompact destructor fixture generator anchors drifted");
    return {
      ...loaded,
      // Taking the valid-only destructor's address makes Wine retain a hosted
      // debugger-only DbgPrint path, which needs an unsupported native
      // Wasm RtlRaiseException function pointer. Trap that unreachable
      // invalid+debug branch in this test tool, instead of simulating success.
      source: source.replace(heapInput, () => heapInput.replace("const", "let") + "\n" +
        `  indexOf(heapSource, ${JSON.stringify(debug)});\n` +
        `  heapSource = heapSource.replace(${JSON.stringify(debug)}, "__builtin_trap();");`)
        .replace(syncAnchor, () => syncAnchor.replace('"RtlpUnWaitCriticalSection"', '"RtlpUnWaitCriticalSection", "RtlDeleteCriticalSection"'))
        .replace(append, () => "    " + JSON.stringify(invoke) + " +\n" + append),
    };
  },
});
