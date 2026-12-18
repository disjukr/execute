import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export const memoryForwards = {RtlMoveMemory:3, RtlFillMemory:3, RtlZeroMemory:2};
export const rtl32 = {
  RtlGetCurrentServiceSessionId:0,
  ...memoryForwards, RtlGetEnabledExtendedFeatures:2, RtlCompareMemory:3, RtlCompareMemoryUlong:3, RtlFillMemoryUlong:3,
  RtlGetExtendedContextLength:2, RtlGetExtendedContextLength2:4,
  RtlInitializeExtendedContext:3, RtlInitializeExtendedContext2:5,
  RtlLocateExtendedFeature:3, RtlLocateExtendedFeature2:4, RtlLocateLegacyContext:2,
  RtlSetExtendedFeaturesMask:3, RtlGetExtendedFeaturesMask:1,
  RtlCopyContext:3, RtlCopyExtendedContext:3,
  vDbgPrintEx:4, vDbgPrintExWithPrefix:5,
  RtlQueryFeatureConfigurationChangeStamp:0, RtlQueryFeatureConfiguration:4, RtlQueryAllFeatureConfigurations:4,
  RtlRegisterFeatureConfigurationChangeNotification:4, RtlUnregisterFeatureConfigurationChangeNotification:1,
  RtlWalkFrameChain:3, RtlCaptureStackBackTrace:4, RtlGetCallersAddress:2,
  RtlInitializeCriticalSection:1, RtlInitializeCriticalSectionAndSpinCount:2,
  RtlEnterCriticalSection:1, RtlLeaveCriticalSection:1, RtlDeleteCriticalSection:1,
  RtlTryEnterCriticalSection:1, RtlInitUnicodeString:2, RtlGUIDFromString:2,
  RtlInitializeBitMap:3, RtlSetAllBits:1, RtlClearAllBits:1, RtlSetBits:3, RtlClearBits:3,
  RtlAreBitsSet:3, RtlAreBitsClear:3, RtlFindSetBits:3, RtlFindClearBits:3,
  RtlFindSetBitsAndClear:3, RtlFindClearBitsAndSet:3,
  RtlNumberOfSetBits:1, RtlNumberOfClearBits:1,
};
export const rtl32Forwards = {
  LdrResolveDelayLoadedAPI:"ResolveDelayLoadedAPI",
  RtlUnwind:"RtlUnwind", RtlCaptureContext:"RtlCaptureContext", RtlRaiseException:"RtlRaiseException",
  VerSetConditionMask:"VerSetConditionMask", RtlInterlockedFlushSList:"InterlockedFlushSList",
  RtlInterlockedPushEntrySList:"InterlockedPushEntrySList", RtlInterlockedPopEntrySList:"InterlockedPopEntrySList",
  RtlInitializeSListHead:"InitializeSListHead", RtlQueryDepthSList:"QueryDepthSList",
  RtlEncodePointer:"EncodePointer", RtlDecodePointer:"DecodePointer",
};

export function writeNtdll32(wine,work,wineFunction) {
  const file = name => readText(join(wine,name));
  // The VM service updates the shared page tables and JIT itself. Retain
  // Wine's i386 argument conversion and writeback, without the optional
  // CPU notification callbacks or the cross-process notification channel.
  const wowPrivate=file("dlls/wow64/wow64_private.h");
  const virtual=file("dlls/wow64/virtual.c");
  function memoryThunk(name) {
    const fn=wineFunction(virtual,"wow64_"+name);
    const notify=indexOf(fn,"    BOOL is_current =");
    const call=indexOf(fn,"    status = "+name+"(");
    const output=indexOf(fn,"    if (!status)",call);
    const checks=name==="NtAllocateVirtualMemory"
      ? fn.slice(indexOf(fn,"    if (!addr &&"),indexOf(fn,"    if (!is_current)")) : "";
    return "static "+fn.slice(0,notify)+checks+
      "    NTSTATUS "+fn.slice(call+4,indexOf(fn,"\n",call))+"\n"+fn.slice(output);
  }
  writeFileSync(join(work,"wine-virtual32.inc"),[
    ...["get_zero_bits","put_addr","put_size"].map(name=>wineFunction(wowPrivate,name)),
    ...["NtAllocateVirtualMemory","NtFreeVirtualMemory","NtProtectVirtualMemory"].map(memoryThunk),
  ].join("\n\n"));
  // i386 records two ULONGs per EBP link. Keep the full pair inside the
  // guest stack even if a frame pointer was reused as a general register.
  const exception=file("dlls/ntdll/exception.c");
  writeFileSync(join(work,"wine-frames32.inc"),[
    wineFunction(file("dlls/ntdll/ntdll_misc.h"),"is_valid_frame")
      .replace("NtCurrentTeb()->Tib.StackLimit","(void *)__readfsdword(8)")
      .replace("NtCurrentTeb()->Tib.StackBase","(void *)(__readfsdword(4)-2*sizeof(ULONG))"),
    "__attribute__((noinline)) "+wineFunction(file("dlls/ntdll/signal_i386.c"),"RtlWalkFrameChain")
      .replace("context.Ebp = frame[0];","if (frame[0] <= context.Ebp) break;\n        context.Ebp = frame[0];"),
    wineFunction(exception,"RtlCaptureStackBackTrace")
      .replace("    skip++;","    if (skip >= 0xffffff || count > MAXDWORD-skip-1) return 0;\n    skip++;"),
    wineFunction(exception,"RtlGetCallersAddress").replace("ARRAY_SIZE(buffer)","ARRAYSIZE(buffer)"),
  ].join("\n"));
  const system=file("dlls/wow64/system.c");
  const native=file("include/winternl.h");
  const wow=file("dlls/wow64/struct32.h");
  function structure(source,name) {
    const end=indexOf(source, "} "+name+(source===wow ? ";" : ","));
    const start=source.lastIndexOf("typedef struct",end);
    if(start<0) throw Error("Missing Wine declaration for "+name);
    return source.slice(start,source.indexOf(";",end)+1)
      .replace(/#ifdef __WINESRC__.*\n([\s\S]*?)#else[\s\S]*?#endif/g,"$1");
  }
  // Keep Wine's declarations next to its conversion functions. The public
  // MinGW structures deliberately omit many fields from the native layout.
  const types=["VM_COUNTERS_EX","SYSTEM_BASIC_INFORMATION","SYSTEM_THREAD_INFORMATION",
    "SYSTEM_EXTENDED_THREAD_INFORMATION","SYSTEM_PROCESS_INFORMATION"];
  const generated=[
    ...types.map(name=>structure(native,name)),
    ...types.map(name=>structure(wow,name+"32")),
    structure(wow,"PROCESS_BASIC_INFORMATION32"),
    structure(wow,"SYSTEM_LOGICAL_PROCESSOR_INFORMATION32"),
    structure(native,"THREAD_BASIC_INFORMATION").replaceAll("THREAD_BASIC_INFORMATION","WINE_THREAD_BASIC_INFORMATION"),
    structure(wow,"THREAD_BASIC_INFORMATION32"),
    wineFunction(file("dlls/wow64/wow64_private.h"),"put_client_id"),
    wineFunction(file("dlls/wow64/process.c"),"put_vm_counters"),
    wineFunction(system,"put_system_basic_information"),
    wineFunction(system,"put_system_proc_info"),
  ].join("\n\n");
  writeFileSync(join(work,"wine-system-info32.inc"),generated.replace(
    /\b_?(?:P?SYSTEM_(?:EXTENDED_THREAD|BASIC|THREAD|PROCESS)_INFORMATION|P?VM_COUNTERS_EX)\b/g,
    name=>"WINE_"+name));
  const unicode=file("dlls/ntdll/rtlstr.c");
  writeFileSync(join(work,"wine-rtl-string32.inc"),
    wineFunction(unicode,"RtlInitUnicodeString").replace("wcslen(source)","lstrlenW(source)")+"\n"+
    wineFunction(unicode,"RtlGUIDFromString"));
  const strings=file("dlls/ntdll/string.c");
  writeFileSync(join(work,"wine-rtl-memory32.inc"),
    ["memmove", ...Object.keys(memoryForwards), "RtlCompareMemory", "RtlCompareMemoryUlong",
      "RtlFillMemoryUlong"].map(name => wineFunction(strings, name)).join("\n"));
  const bitmap=file("dlls/ntdll/rtlbitmap.c");
  writeFileSync(join(work,"wine-bitmap32.inc"),bitmap.slice(indexOf(bitmap,"/* First set bit in a nibble"),
    indexOf(bitmap,"CCHAR WINAPI RtlFindMostSignificantBit")));
}
