import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export function writeTextAnalyzer(wine, work, wineFunction) {
  const root=join(wine,"dlls/dwrite");
  const analyzer=readText(join(root,"analyzer.c"));
  const types=readText(join(root,"dwrite_private.h"));
  const bidi=readText(join(root,"bidi.c"));
  const between=(source, first, last)=>source.slice(indexOf(source,first),indexOf(source,last,indexOf(source,first)));
  for (const name of ["scripts","linebreak","bracket","direction"]) {
    const source=readText(join(root,name+".c"));
    writeFileSync(join(work,"wine-dwrite-"+name+".inc"),source.replace('#include "windef.h"',""));
  }
  copyFileSync(join(root,"scripts.h"),join(work,"wine-dwrite-scripts.h"));
  copyFileSync(join(wine,"include/wine/list.h"),join(work,"wine-dwrite-list.h"));
  const sort=join(wine,"dlls/ntdll/misc.c");
  const sortSource=readText(sort);
  const bidiGuest=bidi.slice(indexOf(bidi,"#define ASSERT"))
    .replace("        qsort(out,","        sort(out,")
    // Stock Wine reserves enough room for the whole paragraph in every
    // isolated run. Grow only when this run actually absorbs another run.
    .replace("sizeof(IsolatedRun) + sizeof(RunChar)*count",
      "sizeof(IsolatedRun) + sizeof(RunChar) * (runs[k].end - runs[k].start + 1)")
    .replace("                    current_isolated->length += (runs[j].end - runs[j].start)+1;",
      `                    int new_length = l + (runs[j].end - runs[j].start + 1);
                    IsolatedRun *grown = HeapReAlloc(GetProcessHeap(), 0, current_isolated,
                        sizeof(*grown) + sizeof(RunChar) * new_length);
                    if (!grown)
                    {
                        free(current_isolated);
                        hr = E_OUTOFMEMORY;
                        goto done;
                    }
                    current_isolated = grown;
                    current_isolated->length = new_length;`)
    .replace("    free(runs);",`done:
    if (FAILED(hr))
    {
        IsolatedRun *run, *next;
        LIST_FOR_EACH_ENTRY_SAFE(run, next, set, IsolatedRun, entry)
        {
            list_remove(&run->entry);
            free(run);
        }
    }
    free(runs);`);
  writeFileSync(join(work,"wine-dwrite-bidi.inc"),[
    bidi.slice(0,indexOf(bidi,"#include")),
    between(types,"static inline unsigned short get_table_entry_16","static inline BOOL is_simulation_valid"),
    between(types,"struct bidi_char\n","extern HRESULT bidi_computelevels"),
    sortSource.slice(0,indexOf(sortSource,"#include")),
    ...["compare_wrapper","swap","small_sort","quick_sort","qsort_s","qsort"].map(name=>wineFunction(sort,name)
      .replace(/^void __cdecl qsort/g,"static void __cdecl sort")
      .replace(/\bqsort_s\(/g,"sort_s(")),
    bidiGuest,
  ].join("\n"));
  writeFileSync(join(work,"wine-dwrite-analysis.inc"),[
    analyzer.slice(0,indexOf(analyzer,"#define COBJMACROS")),
    "static "+wineFunction(join(root,"opentype.c"),"opentype_is_whitespace"),
    between(analyzer,"static inline UINT16 get_char_script","static HRESULT WINAPI dwritetextanalyzer_QueryInterface")
      .replace("    text_source_get_next_u32_char(context);\n\n    sa =",
        "    if (text_source_get_next_u32_char(context)) return context->status;\n\n    sa =")
      .replace("    /* one char length case or normal completion call */",
        "    if (FAILED(context->status)) return context->status;\n\n    /* one char length case or normal completion call */")
      .replace("    state.breakpoints = breakpoints;",
        "    if (FAILED(context.status)) {\n        free(break_class);\n        free(breaks);\n        return context.status;\n    }\n\n    state.breakpoints = breakpoints;"),
    between(analyzer,"static HRESULT WINAPI dwritetextanalyzer_QueryInterface","static HRESULT WINAPI dwritetextanalyzer_AnalyzeNumberSubstitution")
      .replace("    if (IsEqualIID(riid, &IID_IDWriteTextAnalyzer2) ||\n        IsEqualIID(riid, &IID_IDWriteTextAnalyzer1) ||\n        IsEqualIID(riid, &IID_IDWriteTextAnalyzer) ||",
        "    if (!obj) return E_POINTER;\n    if (IsEqualIID(riid, &IID_IDWriteTextAnalyzer) ||")
      .replace("    text_source_context_init(&context, source, position, length);",
        "    if (FAILED(hr = text_source_context_init(&context, source, position, length))) goto done;")
      .replace("    /* Resolve levels using utf-32", "    if (FAILED(hr = context.status)) goto done;\n\n    /* Resolve levels using utf-32"),
    wineFunction(join(root,"analyzer.c"),"dwritetextanalyzer_AnalyzeLineBreakpoints"),
  ].join("\n").replaceAll("IDWriteTextAnalyzer2","IDWriteTextAnalyzer")
    .replaceAll("    if (!length)\n        return S_OK;",
      "    if (!length) return S_OK;\n    if (!source || !sink || length > INT_MAX || position > UINT32_MAX - length) return E_INVALIDARG;"));
}
