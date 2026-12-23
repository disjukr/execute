import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { readText, runCommand, indexOf } from "../../build-tools.js";
import { defaultVersionProfile } from "./version-build.js";
// Compile Wine's current-process VM policy with sparse guest page mappings.

const here = import.meta.dirname;
export function compileVirtual(flags, unix, work) {
  const src = readText(join(unix, "virtual.c"));
  writeFileSync(join(work,"wine-shared-version.inc"),
    defaultVersionProfile(readText(join(unix,"../version.c")))+"\n");
  const privateHeader = readText(join(unix, "unix_private.h"));
  function wineFunction(name, source = src) {
    const match = new RegExp(
      "^(?:static |NTSTATUS WINAPI )[^;{}\\n]*\\b" + name + "\\s*\\([^;{}]*\\)[^{;]*\\{.*?^}",
      "ms",
    ).exec(source);
    if (!match) {
      throw new Error("Missing Wine VM function " + name);
    }
    return match[0];
  }
  function platformBlock(body, condition, replacement) {
    // Replace a complete Unix-only backend block, preserving subsequent policy.
    const pos = indexOf(body, condition);
    const start = indexOf(body, "{", pos + condition.length);
    let depth = 1;
    let end = start + 1;
    while (depth) {
      depth += (body[end] === "{") - (body[end] === "}");
      end += 1;
    }
    return body.slice(0, start) + "{ " + replacement + " }" + body.slice(end);
  }
  const definitions = src.slice(
    indexOf(src, "struct file_view\n{"),
    indexOf(src, "};", indexOf(src, "static const BYTE VIRTUAL_Win32Flags")) + 2,
  );
  // Preserve the upstream Win64 limits and allocation alignment constants.
  let limits = src.slice(indexOf(src, "#ifdef _WIN64", indexOf(src, "static void *address_space_start")));
  limits = limits.slice(0, indexOf(limits, "#endif") + "#endif".length);
  const constants = src.match(/^static const UINT_PTR (?:page_mask|granularity_mask) = .*?;/gm) ?? [];
  const macros = src.match(/^#define ROUND_(?:ADDR|SIZE)\(.*$/gm) ?? [];
  const funcs = [
    "is_beyond_limit",
    "compare_view",
    "find_view",
    "find_view_range",
    "find_view_inside_range",
    "map_free_area",
    "is_view_valloc",
    "get_unix_prot",
    "get_win32_prot",
    "get_vprot_flags",
    "unregister_view",
    "alloc_view",
    "free_view",
    "delete_view",
    "register_view",
    "create_view",
    "set_vprot",
    "set_protection",
    "get_vprot_range_size",
    "map_view",
    "get_committed_size",
    "decommit_pages",
    "remove_pages_from_view",
    "free_pages",
    "allocate_virtual_memory",
    "NtAllocateVirtualMemory",
    "NtFreeVirtualMemory",
    "NtProtectVirtualMemory",
    "get_memory_region_size",
    "fill_basic_memory_info",
  ];
  const bodies = [];
  for (const name of funcs) {
    let body = wineFunction(name);
    if (name === "get_unix_prot" || name === "get_win32_prot") {
      const offeredProtection = name === "get_unix_prot" ? "PROT_NONE" : "PAGE_NOACCESS";
      body = body.replace("{\n", `{\n    if (vprot & VPROT_OFFERED) return ${offeredProtection};\n`);
    }
    if (name === "get_vprot_range_size") {
      body = body.replaceAll(
        "pages_vprot[curr_idx >> pages_vprot_shift]",
        "vm_protections(curr_idx >> pages_vprot_shift)",
      );
    }
    if (name === "create_view") {
      body = body.replace("set_page_vprot( base, size, vprot );",
        "set_view_page_vprot( view, base, size, vprot );");
    }
    if (name === "set_vprot") {
      body = platformBlock(body, "if (!use_kernel_writewatch && view->protect & VPROT_WRITEWATCH)",
        "set_view_page_vprot( view, base, size, vprot );");
    }
    if (name.startsWith("Nt")) {
      body = platformBlock(body, "if (process != NtCurrentProcess())", "return STATUS_INVALID_HANDLE;");
    }
    if (name === "get_committed_size") {
      body = platformBlock(body, "if (view->protect & SEC_RESERVE)", "__builtin_trap();");
    }
    if (name === "allocate_virtual_memory") {
      body = platformBlock(body, "&& (view->protect & SEC_RESERVE))", "__builtin_trap();");
    }
    bodies.push(body);
  }
  // The platform hooks are declared between the Wine types and the policy functions.
  const generated = join(work, "wine-virtual.inc");
  writeFileSync(
    generated,
    src.slice(0, indexOf(src, "*/") + 2) +
      "\n" +
      definitions +
      "\n" +
      limits +
      "\n" +
      constants.concat(macros).join("\n") +
      '\n#include "virtual-platform.h"\n' +
      wineFunction("get_zero_bits_limit", privateHeader) +
      "\n" +
      bodies.join("\n\n"),
  );
  // A loaded module has one mapping shared by all of its guest threads.
  // Separate process groups have isolated linear memories and never write
  // through to the input file. Populate shared PE data in that same mapping.
  const image = wineFunction("map_image_into_view");
  let sections = image.slice(
    indexOf(image, "    /* map all the sections */"),
    indexOf(image, "#ifdef __aarch64__", indexOf(image, "    /* map all the sections */")),
  );
  const shared = indexOf(sections, "        if ((sec[i].Characteristics & IMAGE_SCN_MEM_SHARED)");
  const trace = indexOf(sections, '        TRACE_(module)( "mapping %s section', shared);
  sections =
    sections.slice(0, shared) +
    `
        SIZE_T initialized = sec[i].PointerToRawData && file_start < st.st_size
            ? min(file_size, st.st_size - file_start) : 0;
        if (!prepare_section(view, sec[i].VirtualAddress, map_size, initialized)) goto done;
` +
    sections.slice(trace);
  sections = sections.replaceAll("i = pos = 0", "i = 0");
  sections = sections.replaceAll(
    "memset( ptr + sec[i].VirtualAddress + file_size, 0, end - file_size )",
    "__builtin_memset(vm_host((uintptr_t)ptr + sec[i].VirtualAddress + file_size), 0, end - file_size)",
  );
  const start = indexOf(
    image,
    "    /* set the image protections */",
    indexOf(image, "    /* map all the sections */"),
  );
  const protections = image.slice(start, indexOf(image, "#ifdef VALGRIND", start))
    .replace("vprot |= VPROT_WRITECOPY;",
             "vprot |= (sec[i].Characteristics & IMAGE_SCN_MEM_SHARED) ? VPROT_WRITE : VPROT_WRITECOPY;")
    .replace("if (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)",
             "if (!fd->no_execute && (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE))");
  writeFileSync(join(work, "wine-image.inc"), sections + protections);
  // These inputs are the data for Wine's normalization engine, not host OS
  // dependencies. The core maps only a requested form into the guest.
  const normForms = [[1, "nfc"], [2, "nfd"], [5, "nfkc"], [6, "nfkd"], [13, "idna"]];
  const normTables = normForms.map(([form, name]) => {
    const data = readFileSync(join(unix, "../../../nls/norm" + name + ".nls"));
    if (data.length <= 0x44 || data.length % 2 || data.readUInt16LE(0x28) !== form)
      throw Error("Unexpected Wine normalization table: " + name);
    return `static const unsigned char norm_${name}[] = {${data.join(",")}};`;
  });
  writeFileSync(join(work, "wine-normalization.inc"),
    normTables.join("\n") + "\nstatic const struct norm_blob norm_forms[] = {\n" +
    normForms.map(([form, name]) => `    [${form}] = { norm_${name}, sizeof(norm_${name}) },`).join("\n") +
    "\n};\n");
  const obj = join(work, "virtual.o");
  runCommand([
    ...flags,
    "-fno-strict-overflow",
    "-fno-strict-aliasing",
    "-I",
    work,
    "-I",
    here,
    "-c",
    join(here, "virtual-platform.c"),
    "-o",
    obj,
  ]);
  const sync = readText(join(unix, "sync.c"));
  const blocks = sync.slice(
    indexOf(sync, "union tid_alert_entry\n"),
    indexOf(sync, "static BOOL is_alert_tid_valid"),
  );
  const routines = [
    "get_tid_alert_entry",
    "NtAlertThreadByThreadId",
    "get_absolute_timeout",
    "update_timeout",
    "NtWaitForAlertByThreadId",
  ];
  writeFileSync(
    join(work, "wine-alert.inc"),
    blocks + routines.map((name) => wineFunction(name, sync)).join("\n"),
  );
  const alert = join(work, "alert.o");
  runCommand([...flags, "-I", work, "-c", join(here, "alert-platform.c"), "-o", alert]);
  return [obj, alert];
}
