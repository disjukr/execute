// Build the pinned unkernel driver as a Win64 PE. Keep the driver, SPIR-V
// analysis, command encoding and object tracking in the upstream sources.
import {copyFileSync,readFileSync,readdirSync,writeFileSync} from "node:fs";
import {dirname,join,resolve} from "node:path";
import {outputOf,runCommand} from "../../build-tools.js";

const here=import.meta.dirname;
const vendor=resolve(here,"../../../vendor");
const vk=join(vendor,"unkernel/vk");
const source=name=>readFileSync(join(vk,"icd",name),"utf8").replaceAll("\r\n","\n");
function cut(s,start,end) {
  const i=s.indexOf(start), j=s.indexOf(end,i+1);
  if (i<0 || j<0) throw Error("kwvk source changed at "+start+" .. "+end);
  return s.slice(i,j);
}
function patch(s,from,to) {
  if (typeof from==="string" ? !s.includes(from) : !from.test(s))
    throw Error("kwvk source changed at "+from);
  return s.replace(from,()=>to);
}

function driver() {
  let s=source("icd.c");
  for(const [before,after] of [
    [/#include <math.h>[\s\S]+?#define API VKAPI_ATTR/,"#define API"],
    [cut(s,"int kw_stats_on","static uint64_t round4"),"int kw_stats_on;\n"],
    [/\t\{VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME.*\n\t\{VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME.*\n/,
      "\t{VK_KHR_WIN32_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_SPEC_VERSION},\n"],
    [/\t\{"VK_KHR_xcb_surface".*\n\t\{"VK_KHR_xlib_surface".*\n/,""],
    [/uint64_t ram = .*sysconf.*;/,"uint64_t ram = kw_physical_memory();"],
    [cut(s,"\tconst char *dir = getenv(\"KWVK_SPIRV_DIR", "\tsend_msg(d, &j, ci->pCode"),""],
    ["free(m->shadow);","_aligned_free(m->shadow);"],
    [/struct timespec t;\n\tclock_gettime.*\n\treturn .*t\.tv_nsec;/,"return kw_now();"],
    [/struct timespec ts = \{left.*\n\t\t\tnanosleep.*;/,"Sleep(kw_millis(left));"],
    [/struct timespec ts;\n\tclock_gettime\(CLOCK_REALTIME[\s\S]+?pthread_cond_timedwait.*;/,
      "SleepConditionVariableSRW(cv, mu, kw_millis(ns), 0);"],
    ["E(vkCreateInstance),","E(vkEnumerateInstanceLayerProperties), E(vkCreateInstance),"],
    [cut(s,"static API VkResult CALL kw_vkGetPipelineCacheData(","static API VkResult CALL kw_vkMergePipelineCaches("),
      '#include "pipeline-cache.h"\n'],
    ["*out = (VkPipelineCache)(uintptr_t)calloc(1, 8);\n\treturn VK_SUCCESS;",
      "*out = (VkPipelineCache)(uintptr_t)calloc(1, 8);\n\treturn *out ? VK_SUCCESS : VK_ERROR_OUT_OF_HOST_MEMORY;"],
    ["static API VkResult CALL kw_vkBindBufferMemory2(",
      '#include "memory-requirements.h"\nstatic API VkResult CALL kw_vkBindBufferMemory2('],
    ["E(vkGetBufferMemoryRequirements2),",
      "E(vkGetDeviceBufferMemoryRequirements), E(vkGetDeviceImageMemoryRequirements), " +
      "E(vkGetDeviceImageSparseMemoryRequirements), E(vkGetBufferMemoryRequirements2),"],
    ['strcmp(name, "vkGetInstanceProcAddr") &&',
      'strcmp(name, "vkGetInstanceProcAddr") && strcmp(name, "vkEnumerateInstanceLayerProperties") &&'],
  ]) s=patch(s,before,after);
  return s;
}

function wsi() {
  const s=source("wsi.c");
  let caps=cut(s,"static API VkResult CALL kw_vkGetPhysicalDeviceSurfaceCapabilitiesKHR","/* the ICD makes its own surfaces");
  caps=patch(caps,cut(caps,"\tc->currentExtent.width =","\tc->minImageExtent.width"),
    "\tif (!kw_client_extent(s, &c->currentExtent)) return VK_ERROR_SURFACE_LOST_KHR;\n");
  caps=patch(caps,/\tif \(SURF\(s\)->platform.*\n\t\tc->supportedCompositeAlpha.*\n/,"");
  caps=patch(caps,"\twl_surface_roundtrip(SURF(s));","\t(void)s;");
  let swap=cut(s,"static API VkResult CALL kw_vkCreateSwapchainKHR","/* debugging: KWVK_DUMP");
  for(const [start,end] of [
    ["\tif (is_x11(sc->surf))","\tVkImageCreateInfo ic ="],
    ["\tif (sc->external)","\t*out = (VkSwapchainKHR)"],
    ["\twl_teardown(sc);\n\tif (sc->xgc)","\tfree(sc);"],
    ["\t/* external buffers: the image", "\t*idx = sc->next;"],
  ]) swap=swap.replace(cut(swap,start,end),"");
  swap=patch(swap,"\text_drain(sc);","");
  swap=patch(swap,"\tsc->dev = d;","\tif (!sc) return VK_ERROR_OUT_OF_HOST_MEMORY;\n\tsc->dev = d;");
  let queue=s.slice(s.indexOf("static API VkResult CALL kw_vkQueuePresentKHR"));
  queue=patch(queue,cut(queue,"\tE(vkGetPhysicalDeviceWaylandPresentationSupportKHR)", "\tE(vkCreateSwapchainKHR)"),
    "\tE(vkGetPhysicalDeviceWin32PresentationSupportKHR), E(vkDestroySurfaceKHR), E(vkCreateWin32SurfaceKHR),\n");
  return caps+swap+queue;
}

export function buildVkGuest(zig,work,assets) {
  const run=(...args)=>runCommand([zig,...args],work);
  const put=(name,s)=>writeFileSync(join(work,name),s);
  const link=source("link.c");
  const protocol=cut(link,"static void jb_grow","/* ---- link ---- */")+
    cut(link,"uint32_t link_id","static int write_all")+cut(link,"void link_lose","/* called with mu held, reading flag");
  put("kw-protocol.inc",protocol);
  const header=source("kwvk.h");
  put("kwvk.h",patch(header,cut(header,"#define VK_USE_PLATFORM_WAYLAND_KHR","#define KW_EXPORT"),'#include "port.h"\n'));
  copyFileSync(join(vendor,"wine/include/wine/vulkan.h"),join(work,"kw-vulkan.h"));
  const dll=patch(driver(),'#include "kwvk.h"','#include "kwvk.h"\n#include "surface.h"')+"\n#undef E\n"+wsi();
  put("kw-driver.c",dll.replaceAll("static API ","API "));
  const names=[...dll.matchAll(/\bE\((vk\w+)\)/g)].map(m=>m[1]);
  if (names.length<170 || !names.includes("vkQueuePresentKHR")) throw Error("missing kwvk procedures");
  for (const [file,obj] of [[join(work,"kw-driver.c"),"driver"],[join(vk,"icd/spirv.c"),"spirv"],[join(here,"port.c"),"port"]])
    run("cc","-target","x86_64-windows-gnu","-std=gnu17","-O2","-ffreestanding","-fno-builtin",
        "-fno-stack-protector","-mno-stack-arg-probe","-iquote",work,"-iquote",here,"-iquote",join(vk,"icd"),
        "-c",file,"-o","kw-"+obj+".obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/out:vulkan-1.dll",
    ...names.map(n=>"/export:"+n+"=kw_"+n),"kw-driver.obj","kw-spirv.obj","kw-port.obj","guest-gui.obj",
    "kernel32.lib","user32.lib","ucrtbase.lib");
  copyFileSync(join(work,"vulkan-1.dll"),join(assets,"vulkan-1.dll"));
}


function writeVkNotices(directory) {
  const {packages}=JSON.parse(outputOf(["cargo","metadata","--locked","--offline","--format-version","1",
    "--filter-platform","wasm32-unknown-unknown"],join(vk,"naga")));
  const text=[
    "vulkan-1.dll and kwvk-naga.wasm use unkernel's vk/icd and vk/naga (GPL-2.0-or-later).",
    "vulkan.js includes the unkernel WebGPU renderer under the MIT license.",
    readFileSync(join(vendor,"unkernel/LICENSE-MIT"),"utf8"),
    cut(readFileSync(join(vendor,"unkernel/THIRD-PARTY.md"),"utf8"),
      "## The guest Vulkan translator", "The guest's Vulkan ICD"),
    "Vulkan header declarations (Apache-2.0)",
    cut(readFileSync(join(vendor,"wine/include/wine/vulkan.h"),"utf8"),"/* Automatically","*/")+"*/",
  ];
  for (const pkg of packages) {
    if (!pkg.source) continue;
    text.push(pkg.name+" "+pkg.version+" ("+pkg.license+")");
    const dir=dirname(pkg.manifest_path);
    for (const f of readdirSync(dir)) {
      if (/^LICENSE([.-](MIT|UNICODE|txt))?$/i.test(f)) text.push(readFileSync(join(dir,f),"utf8"));
    }
  }
  writeFileSync(join(directory,"Vulkan.txt"),text.join("\n\n"));
}

export async function buildVkHost(assets,target,licenses) {
  const {build}=await import("vite");
  runCommand(["cargo","build","--release","--locked","--target","wasm32-unknown-unknown",
    "--target-dir",target],join(vk,"naga"));
  if (licenses) writeVkNotices(licenses);
  copyFileSync(join(target,"wasm32-unknown-unknown/release/kwvk_naga.wasm"),join(assets,"kwvk-naga.wasm"));
  await build({
    configFile:false,root:resolve(here,"../.."),publicDir:false,logLevel:"warn",
    build:{target:"esnext",outDir:assets,emptyOutDir:false,
      lib:{entry:resolve(here,"../../browser/graphics/vulkan-runtime.js"),formats:["es"],fileName:()=>"vulkan.js"}},
  });
}
