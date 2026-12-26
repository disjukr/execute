// Build the pinned unkernel driver as a Win64 PE. Keep the driver, SPIR-V
// analysis, command encoding and object tracking in the upstream sources.
import {copyFileSync,readFileSync,rmSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";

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

function readback(s) {
  // Keep the ICD's range selection, dirty tracking and shadow merge.
  // The Win32 link completes a request before link_send returns.
  s=patch(s,"uint32_t rs[MAXR];","uint64_t sizes[MAXR];");
  s=patch(s,cut(s,"struct jb j = {0};","\n\t\t\t}"),
    "bs[n] = b;\n\t\t\t\toffs[n] = lo;\n\t\t\t\tsizes[n++] = hi - lo;");
  s=patch(s,cut(s,"\t\tpthread_mutex_unlock(&d->mu);","\t\tif (!more || d->link->dead)"),
    "\t\tif (n) win_read_buffers(d, n, bs, offs, sizes);\n\t\tpthread_mutex_unlock(&d->mu);\n");
  return '#include "readback.h"\n'+s;
}

// Snapshot the data when recording. Only the lengths go into the JSON.
// Concatenating secondary or primary command streams concatenates their
// payloads in exactly the same order, even when a buffer is used twice.
function binaryCommands(s) {
  for (const [before, after] of [
    ["jb_reset(&cb->cmds);", "jb_reset(&cb->cmds);\n\tjb_reset(&cb->payload);"],
    ["jb_free(&cb->cmds);", "jb_free(&cb->cmds);\n\tjb_free(&cb->payload);"],
    ["j_bytes(b, data, size);", "jb_u64(b, size);\n\tif (size) jb_put(&CB(c)->payload, data, size);"],
    ["j_bytes(b, v, size);", "jb_u64(b, size);\n\tif (size) jb_put(&CB(c)->payload, v, size);"],
    ["jb_put(&p->cmds, s->cmds.p, s->cmds.n);",
      "jb_put(&p->cmds, s->cmds.p, s->cmds.n);\n\t\tif (s->payload.n) jb_put(&p->payload, s->payload.p, s->payload.n);"],
    ["int writes_mapped = 0;", "struct jb combined = {0};\n"+
      "\tconst struct jb *payload = ncb == 1 ? &cbs[0]->payload : &combined;\n\tint writes_mapped = 0;"],
    ["jb_put(&j, cb->cmds.p, cb->cmds.n);",
      "jb_put(&j, cb->cmds.p, cb->cmds.n);\n\t\t\tif (ncb > 1 && cb->payload.n) jb_put(&combined, cb->payload.p, cb->payload.n);"],
    ["f->r = link_send(d->link, &j, NULL, 0, 1);", "f->r = kw_submit_now(d->link, &j, payload, 1);"],
    ["fast = link_send(d->link, &j, NULL, 0, 1);", "fast = kw_submit_now(d->link, &j, payload, 1);"],
    ["link_send(d->link, &j, NULL, 0, 0);", "kw_submit_now(d->link, &j, payload, 0);"],
    ["kw_stats.submit_json += j.n;", "jb_free(&combined);\n\tkw_stats.submit_json += j.n;"],
  ]) s=patch(s,before,after);
  return s;
}

function driver() {
  let s=binaryCommands(source("icd.c"));
  const reads=cut(s,"void kw_readback(struct kw_device *d,","/* ---- buffers ---- */");
  for(const [before,after] of [
    [reads,readback(reads)],
    [cut(s,"static struct jb *cmd(VkCommandBuffer", "#define BUFID"),'#include "record.h"\n'],
    [/#include <math.h>[\s\S]+?#define API VKAPI_ATTR/,"#define API"],
    [cut(s,"/* The host's maxBindGroups:", "static uint32_t lim("),""],
    [cut(s,"\t/* Every bind group is a set;", "\tl->maxPerStageDescriptorSamplers"),
      "\tl->maxBoundDescriptorSets = KW_MAX_SETS;\n"],
    [cut(s,"\tif (ci->pushConstantRangeCount && ci->setLayoutCount >= kw_bind_groups)",
      "\tstruct kw_device *d = DEV(dh);"),
      "\tif (ci->setLayoutCount > KW_MAX_SETS) return VK_ERROR_FEATURE_NOT_PRESENT;\n"],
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
    ["f->fullDrawIndexUint32 = 1;", "f->fullDrawIndexUint32 = 1;\n\tf->logicOp = 1;\n"+
      "\tf->geometryShader = f->multiViewport = f->vertexPipelineStoresAndAtomics = VK_TRUE;\n"+
      "\tf->largePoints = f->shaderTessellationAndGeometryPointSize = VK_TRUE;"],
    ["l->pointSizeRange[0] = l->pointSizeRange[1] = 1;",
      "l->pointSizeRange[0] = 1;\n\tl->pointSizeRange[1] = t2;\n\tl->pointSizeGranularity = 1.0f/16;"],
    ["l->maxViewports = 1;", "l->maxViewports = 16;\n"+
      "\tl->maxGeometryShaderInvocations = 32;\n\tl->maxGeometryInputComponents = l->maxVertexOutputComponents;\n"+
      "\tl->maxGeometryOutputComponents = l->maxFragmentInputComponents;\n"+
      "\tl->maxGeometryOutputVertices = 256;\n\tl->maxGeometryTotalOutputComponents = 1024;"],
    ["{VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME, 1},",
      "{VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME, 1},\n\t{VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME, 1},\n"+
      "\t{VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME, VK_EXT_PROVOKING_VERTEX_SPEC_VERSION},"],
    ["x->hostQueryReset = VK_TRUE;","x->hostQueryReset = VK_TRUE;\n\t\t\tx->bufferDeviceAddress = VK_TRUE;\n"+
      "\t\t\tx->shaderOutputViewportIndex = VK_TRUE;"],
    ["case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES:",
      "case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT:\n"+
      "\t\t\tZBODY(s, VkPhysicalDeviceProvokingVertexFeaturesEXT);\n"+
      "\t\t\t((VkPhysicalDeviceProvokingVertexFeaturesEXT *)s)->provokingVertexLast = VK_TRUE;\n\t\t\tbreak;\n"+
      "\t\tcase VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES:"],
    ["case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES:",
      "case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_PROPERTIES_EXT:\n"+
      "\t\t\tZBODY(s, VkPhysicalDeviceProvokingVertexPropertiesEXT);\n"+
      "\t\t\t((VkPhysicalDeviceProvokingVertexPropertiesEXT *)s)->provokingVertexModePerPipeline = VK_TRUE;\n\t\t\tbreak;\n"+
      "\t\tcase VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES:"],
    ["jb_float(j, rs->lineWidth);", "jb_float(j, rs->lineWidth);\n"+
      "\t\tfor (const VkBaseInStructure *v=rs->pNext; v; v=v->pNext)\n"+
      "\t\t\tif (v->sType == VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT &&\n"+
      "\t\t\t    ((const VkPipelineRasterizationProvokingVertexStateCreateInfoEXT *)v)->provokingVertexMode == VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT)\n"+
      '\t\t\t\tJS(j, ",\\"provokingVertexLast\\":true");'],
    ["ZBODY(s, VkPhysicalDeviceBufferDeviceAddressFeatures);",
      "ZBODY(s, VkPhysicalDeviceBufferDeviceAddressFeatures);\n\t\t\t((VkPhysicalDeviceBufferDeviceAddressFeatures *)s)->bufferDeviceAddress = VK_TRUE;"],
    [cut(s,"static API VkDeviceAddress CALL kw_vkGetBufferDeviceAddress(","static API uint64_t CALL kw_vkGetBufferOpaqueCaptureAddress("),
      '#include "device-address.h"\n'],
    // A pointer can be loaded from another buffer, outside the descriptor
    // sets tracked by the command buffer. Include mapped address targets.
    ["int writes_mapped = 0; /* the GPU", "int writes_mapped = 0;\n"+
      "\tfor (struct kw_buffer *b = d->buffers; b; b = b->next) if (b->addressed && b->mem && b->mem->shadow) {\n"+
      "\t\tsend_diff(d, b);\n\t\tkw_ranges_add(&b->dirty, 0, b->size);\n\t\twrites_mapped = 1;\n\t}\n\t/* the GPU"],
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
    cut(link,"uint32_t link_id","static int write_all")+
    cut(link,"void link_lose","void reply_free")+cut(link,"static struct kw_reply *take(","/* called with mu held, reading flag");
  const formatted=patch(protocol,"int n = vsnprintf(tmp, sizeof tmp, fmt, ap);",
    "if (append_fields(b, fmt, ap)) { va_end(ap); return; }\n"+
    "\tva_end(ap);\n\tva_start(ap, fmt);\n\tint n = vsnprintf(tmp, sizeof tmp, fmt, ap);");
  const decimal='int n = snprintf(tmp, sizeof tmp, "%.9g", f);';
  put("kw-protocol.inc",patch(formatted,decimal,"if (append_integral_float(b, f)) return;\n\t"+decimal));
  let header=patch(source("kwvk.h"),"struct kw_buffer *next, *prev;","struct kw_buffer *next, *prev;\n\tint addressed;");
  header=patch(header,"struct jb cmds;","struct jb payload;\n\tstruct jb cmds;");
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
  copyFileSync(join(vendor,"unkernel/LICENSE"),join(directory,"Vulkan-ICD.txt"));
  const text=[
    "vulkan-1.dll uses unkernel's vk/icd (GPL-2.0-or-later).",
    "vulkan.js includes the unkernel WebGPU renderer under the MIT license.",
    readFileSync(join(vendor,"unkernel/LICENSE-MIT"),"utf8"),
    "Vulkan header declarations (Apache-2.0)",
    cut(readFileSync(join(vendor,"wine/include/wine/vulkan.h"),"utf8"),"/* Automatically","*/")+"*/",
  ];
  writeFileSync(join(directory,"Vulkan.txt"),text.join("\n\n"));
}

// Keep guest and host at the same revision. Apply the Windows port at
// build time and fail if an upstream change moves a hook.
function rendererPort() {
  const module=JSON.stringify(resolve(here,"../../browser/graphics/vulkan-layout.js").replaceAll("\\","/"));
  return {name:"execute-vulkan",enforce:"pre",transform(source,id) {
    if (!/\/unkernel\/js\/core\/vk-(host|exec|formats)\.ts$/.test(id)) return;
    let s=source.replaceAll("\r\n","\n");
    if (id.endsWith("vk-formats.ts")) {
      s="import {tierOneFormat} from "+module+";\n"+s;
      s=patch(s,'def(68, "rgb10a2uint"', 'def(65, undefined, "uint32", 4, 0);\ndef(68, "rgb10a2uint"');
      s=patch(s,"const t = info.tex;",'const t = info.tex;\n'+
        '\t\tif (features.has("texture-formats-tier1")) caps = tierOneFormat(t,caps,CAP_STORAGE,CAP_COLOR,CAP_BLEND);');
      for (const [vk,name] of [[70,"r"],[77,"rg"],[91,"rgba"]]) for (const signed of [0,1]) {
        const norm=(signed?"s":"u")+"norm";
        const vertex=norm+"16"+(name.length>1?"x"+name.length:"");
        const prefix="def("+(vk+signed)+", ";
        s=patch(s,prefix+'undefined, "'+vertex+'", '+(2*name.length)+', 0);',
          prefix+'"'+name+'16'+norm+'", "'+vertex+'", '+(2*name.length)+
          ', SFRB | CAP_STORAGE, "float", "texture-formats-tier1");');
      }
    } else if (id.endsWith("vk-host.ts")) {
      // The guest transfer validates complete frames, including both
      // header words, against the unsigned length of a Win32 packet.
      s=patch(s,"const VK_MAX_FRAME = 1 << 28;", "const VK_MAX_FRAME = 0xffffffff - 8;");
      s=patch(s,"const padded = (jlen + 3) & ~3;", "const padded = Math.ceil(jlen / 4) * 4;");
      s="import {unpackCommandBytes} from "+module.replace("vulkan-layout","vulkan-submit")+";\n"+
        "import {readBuffers} from "+module.replace("vulkan-layout","vulkan-readback")+";\n"+
        "import {fetchSamplers,needsSamplerState,shaderSlots,refineLayout,logicState,descriptorPlan} from "+module+";\n"+
        "import {graphicsStages,orderedStages,primitiveOptions} from "+module.replace("vulkan-layout","vulkan-primitives")+";\n"+s;
      s=patch(s,'for (const st of msg.stages || []) {\n\t\t\tconst kind = st.stage === 1',
        'for (const st of orderedStages(msg)) {\n\t\t\tconst kind = st.stage === 8 ? "geometry" : st.stage === 1');
      s=patch(s,"const stages = c.stages(msg, pl.setLayouts.length, pl.setLayouts);",
        "const {stages,preRaster}=graphicsStages(c,msg,c.stages(msg,pl.setLayouts.length,pl.setLayouts));");
      // Compile the render variant once its required sampler descriptors
      // are bound. Validation of this variant belongs to its queue submit.
      s=patch(s,"if (sp) pipelineVariant(c, p, sp,",
        "if (sp && !needsSamplerState(stages)) pipelineVariant(c, p, sp,");
      s=patch(s,'const bindings = (vi.vertexBindingDescriptions || [])','const bindings = preRaster?[]:(vi.vertexBindingDescriptions || [])');
      s=patch(s,"const topo = msg.inputAssemblyState?.topology ?? 3;","const topo = preRaster?.rasterTopology ?? msg.inputAssemblyState?.topology ?? 3;");
      s=patch(s,'kind: "graphics",\n\t\tmsg,','kind: "graphics",\n\t\tpreRaster,\n\t\tmsg,');
      s=patch(s,"const topoN = eff.topology ?? p.topology;","const topoN = p.preRaster ? p.topology : eff.topology ?? p.topology;");
      s=patch(s,'cullMode: rs.cullMode === 1 ?', 'cullMode: p.preRaster?.pointLocation!==undefined ? "none" : rs.cullMode === 1 ?');
      s=patch(s,"vkCreateBuffer(c, msg) {",
        'vkGetBufferDeviceAddress(c,msg) { c.get(msg.buffer,"buffer").addressed=true; },\n\tvkCreateBuffer(c, msg) {');
      s=patch(s,"vkQueueSubmit(c, msg) {","async vkQueueSubmit(c, msg, bin) {");
      s=patch(s,"readBuffer(c, msg) {",
        "readBuffers(c, msg) { return readBuffers(c,msg.ranges,BU,MAP_READ); },\n\treadBuffer(c, msg) {");
      s=patch(s,"done = runSubmit(c, msg.cmds || []);",
        "({done}=await runSubmit(c,unpackCommandBytes(msg.cmds||[],bin)));");
      s=patch(s,'const pl = this.get(layoutId, "pipelineLayout");',
        'const pl = this.get(layoutId, "pipelineLayout");\n\t\tconst plan=descriptorPlan(this,pl.setLayouts);');
      s=patch(s,"s < pl.setLayouts.length; s++","s < Math.max(1,plan?.layouts.length??pl.setLayouts.length); s++");
      s=patch(s,"const dsl = pl.setLayouts[s] ?", "const dsl = plan ? plan.layouts[s] : pl.setLayouts[s] ?");
      s=patch(s,"return { layout, sets, pushGroup, pushSize,", "return { layout, sets, plan, pushGroup, pushSize,");
      s=patch(s,"if (arrays) opts.arrays = arrays;", "if (arrays && !opts.descriptorMap) opts.arrays = arrays;");
      s=patch(s,'if (topts.stage === "compute" && !keepReadOnly)',
        'if (topts.stage === "compute" && !keepReadOnly && !res.internal)');
      s=patch(s,'{ t: "sampler", gpu: c.dev.createSampler(desc), filtering }',
        '{ t: "sampler", gpu: c.dev.createSampler(desc), filtering, state:msg }');
      s=patch(s,/\t\tif \(\[msg\.addressModeU,.*CLAMP_TO_BORDER.*\n/,"");
      s=patch(s,/\t\tif \(msg\.unnormalizedCoordinates\) c\.log\(.*\n/,"");
      s=patch(s,'if (!p.layout.hasStorageTex) return p;\n\t\tlet key = "";',
        'const sampling=fetchSamplers(this,p.stages,sets,dkey);\n'+
        '\t\tif (!p.layout.hasStorageTex && !sampling) return p;\n'+
        '\t\tlet key = sampling ? JSON.stringify(sampling) : "";');
      s=patch(s,"const opts = { ...st.opts, storageFormats: formats };",
        "if (!Object.keys(formats).length && !st.res.fetchSamplers?.some(t=>sampling?.[t.key])) return st;\n"+
        "\t\t\tconst opts = { ...st.opts, storageFormats: formats, fetchSamplers:sampling };");
      // WebGPU derives the aspect-specific format of a depth/stencil view.
      s=patch(s,"gv = img.tex.createView(desc);",
        'if (ds && desc.aspect !== "all") delete desc.format;\n\t\tgv = img.tex.createView(desc);');
      s=patch(s,'if (kind === "vertex") opts.flipY = !this.noFlip;',
        'if (kind === "vertex") { opts.flipY = !this.noFlip; '+
        'opts.vertexFormats = Object.fromEntries((msg.vertexInputState?.vertexAttributeDescriptions ?? []).map(a => [a.location,a.format])); }');
      s=patch(s,"const renderable = (info.caps & 20)",
        "const caps = formatCaps(info, c.dev.features);\n\tconst renderable = (caps & 20)");
      s=patch(s,"msg.usage & 8 && info.caps & 32","msg.usage & 8 && caps & 32");
      s=patch(s,"a.blendEnable && fi && fi.caps & 8","!cb.logicOpEnable && a.blendEnable && fi && formatCaps(fi,c.dev.features) & 8");
      s=patch(s,/\t\tif \(cb\.logicOpEnable\) c\.log\(.*\n/,"");
      // WebGPU requires an attachment even for passes whose only outputs
      // are storage writes. Use a discarded depth plane with testing off.
      s=patch(s,"if (sp.depthFormat) {",
        'if (!sp.depthFormat && !sp.colorFormats.some(Boolean)) desc.depthStencil={format:"depth16unorm",depthWriteEnabled:false,depthCompare:"always"};\n'+
        "\tif (sp.depthFormat) {");
      s=patch(s,"if (keepReadOnly && kind ===", "shaderSlots(this,setLayouts,opts);\n"+
        '\t\t\tif (kind==="fragment") opts.logic=logicState(this,msg,vkFormat);\n\t\t\tif (keepReadOnly && kind ===');
      // Provoking vertex mode only matters for flat interpolation. Wait
      // until the host has reflected the matching fragment inputs.
      s=patch(s,"const { module, res, check } = this.translate(sm, opts);",
        "primitiveOptions(msg,opts,out,vkFormat,this.dev);\n\t\t\tconst { module, res, check } = this.translate(sm, opts);");
      s=patch(s,"const entries = [...byWgsl.values()];","const entries = [...byWgsl.values()]; refineLayout(entries,stages,s);");
      s=patch(s,"if (e.buffer?.hasDynamicOffset) {","if (e.packedPush) dynIdx.push(-1); else if (e.buffer?.hasDynamicOffset) {");
      s=patch(s,"if (pushSize > 0) {","if (pushSize > 0 && sets.length < this.dev.limits.maxBindGroups) {");
      s=patch(s,"const [vkb, el] = slot.src.get(e.binding) ||",
        "if (e.internal) { entries.push({binding:e.binding,resource:slot.internal[e.internal]}); continue; }\n"+
        "if (e.packedPush) { entries.push({binding:e.binding,resource:{buffer:slot.pushBuffer,size:256}}); continue; }\n"+
        "\t\t\tconst [vkb, el] = slot.src.get(e.binding) ||");
      s=patch(s,/\t\tif \(pushSize && setLayouts.length > 3\).*\n/,"");
    } else {
      s="import {bindPacked,clearSlices,copyDepthRows} from "+module+";\n"+
        "import {executeCommand,attachRasterExtent} from "+module.replace("vulkan-layout","vulkan-emulation")+";\n"+s;
      s=patch(s,"len(k.data) | 0","k.data?.length | 0");
      s=patch(s,"const data = Uint8Array.from(k.data || []);",
        "const data = k.data instanceof Uint8Array ? k.data : Uint8Array.from(k.data || []);");
      s=patch(s,"const padded = new Uint8Array(size);\n\t\t\t\tpadded.set(data);",
        "const padded = data.length === size ? data : new Uint8Array(size);\n\t\t\t\tif (padded !== data) padded.set(data);");
      const encoder=cut(s,'\t\tthis.enc = c.dev.createCommandEncoder({ label: "kwvk submit"','\n\t}\n\n\tocclusionPool?');
      s=patch(s,encoder,"this.resumeSubmit();\n\t}\n\n\tresumeSubmit() {\n"+
        "\t\tconst c=this.c,cmds=this.cmds.slice(this.index);\n"+
        "\t\tthis.pushOffVer=-1; this.pushOff=-1; this.packedGroups?.clear();\n"+encoder);
      s=patch(s,"export function runSubmit(c: Conn, cmds: any[]): Promise<void> {",
        "export async function runSubmit(c: Conn, cmds: any[]) {");
      s=patch(s,"const ex = new Exec(c, cmds);","const ex = new Exec(c, cmds); ex.dkey=dkey;");
      s=patch(s,"ex.run(k);","const wait=executeCommand(ex,k); if (wait) await wait;");
      s=patch(s,"\treturn done;\n}\n\n/**\n * Resolve the queries","\treturn {done};\n}\n\n/**\n * Resolve the queries");
      s=patch(s,'if (!e.buffer || e.kwTexel === "params")','if (!e.buffer || e.internal || e.packedPush || e.kwTexel === "params")');
      // A command may need a compute/transfer pass between two draws. Keep
      // all attachments and resume without replaying render-pass clears.
      s=patch(s,"beginSubpass(): void {","beginSubpass(resume=false): void {");
      s=patch(s,"=> pass.first.get(a) === rp.subpass;","=> !resume && pass.first.get(a) === rp.subpass;");
      s=patch(s,'(!last(a) || op !== 1 || partial ? "store" : "discard")','"store"');
      s=patch(s,"this.prepareFans();","if (!resume) this.prepareFans();");
      s=patch(s,"const all = new Map(atts.map",
        "if (!atts.length) { width=k.renderArea.offset.x+k.renderArea.extent.width; height=k.renderArea.offset.y+k.renderArea.extent.height; }\n"+
        "\t\tconst all = new Map(atts.map");
      s=patch(s,"this.pass = this.enc.beginRenderPass(desc);",
        "if (!desc.depthStencilAttachment && !colorAttachments.some(Boolean)) attachRasterExtent(this,desc,rp,sp);\n"+
        "\t\tthis.pass = this.enc.beginRenderPass(desc);");
      // vkCmdClearAttachments ignores the draw viewport and depth range.
      // They may still describe a different framebuffer from an earlier pass.
      s=patch(s,"for (const a of k.attachments || []) {",
        "this.pass.setViewport(0,0,rp.width,rp.height,0,1);\n\t\tfor (const a of k.attachments || []) {");
      s=patch(s,"const view = this.renderableView(img, (r.baseMipLevel || 0) + m,",
        'if (!ds && img.tex.dimension !== "2d") {\n'+
        "\t\t\t\t\t\tclearSlices(this,img,(r.baseMipLevel || 0)+m,clearColorOf(color,img.format)); continue;\n"+
        "\t\t\t\t\t}\n\t\t\t\t\tconst view = this.renderableView(img, (r.baseMipLevel || 0) + m,");
      s=patch(s,/\t\t\tconst bg = st\.sets\[s\].*\n/,"");
      s=patch(s,"const offs = slot.dynIdx.map((i: number) => vk[i] ?? 0);",
        "const offs = slot.dynIdx.map((i: number) => vk[i] ?? 0);\n"+
        "\t\t\tconst bg = slot.dynIdx.includes(-1) || slot.entries.some(e=>e.internal) ? bindPacked(this,slot,st.sets[s],o,offs) : "+
        "st.sets[s] || !slot.entries.length ? this.c.bindGroup(st.sets[s],slot,o) : this.c.placeholderBindGroup(s,slot);");
      s=patch(s,"if (bytesPerRow % 256 === 0) {",
        "if (hasDepth(img.format) || hasStencil(img.format)) {\n"+
        "\t\t\treturn copyDepthRows(this,b.buf,{texture:img.tex,mipLevel:sub.mipLevel || 0,origin:[off.x || 0,off.y || 0,z0],aspect},"+
        "base,rowLen,rowsPerImage,w,h,d,img.info.vk,toImage);\n\t\t}\n"+
        "\t\tif (bytesPerRow % 256 === 0) {");
    }
    return {code:s,map:null};
  }};
}

export async function buildVkHost(assets,licenses) {
  const {build}=await import("vite");
  if (licenses) writeVkNotices(licenses);
  // Drop the obsolete translator left by incremental builds of older versions.
  rmSync(join(assets,"kwvk-naga.wasm"),{force:true});
  await build({
    configFile:false,root:resolve(here,"../.."),publicDir:false,logLevel:"warn",plugins:[rendererPort()],
    build:{target:"esnext",outDir:assets,emptyOutDir:false,
      lib:{entry:resolve(here,"../../browser/graphics/vulkan-runtime.js"),formats:["es"],fileName:()=>"vulkan.js"}},
  });
}
