// SPDX-License-Identifier: MIT
// DXBC signature registers and the corresponding WGSL interfaces.
export const lanes = "xyzw";
export function check(ok, reason) {
  if (!ok) throw Error("SM4: " + reason);
}
const vector = (n, type = "f32") => n === 1 ? type : "vec" + n + type[0];
const systemNames = [
  "", "SV_POSITION", "SV_CLIPDISTANCE", "SV_CULLDISTANCE", "SV_RENDERTARGETARRAYINDEX",
  "SV_VIEWPORTARRAYINDEX", "SV_VERTEXID", "SV_PRIMITIVEID", "SV_INSTANCEID",
  "SV_ISFRONTFACE", "SV_SAMPLEINDEX",
];
const builtins = {
  1:"position", 6:"vertex_index", 7:"primitive_index", 8:"instance_index",
  9:"front_facing", 10:"sample_index",
};

// The signature stores no physical register for depth and coverage. The
// operand type, rather than a register number, selects each scalar output.
const scalarOutputs = new Map([
  ["SV_DEPTH",12], ["SV_COVERAGE",15], ["SV_DEPTHGREATEREQUAL",38], ["SV_DEPTHLESSEQUAL",39],
]);
export const register = r => r.reg !== 0xffffffff ? r.reg : r.semantic === "SV_COVERAGE" ? "Mask" : "Depth";
export const scalarOutput = (outputs, type) => outputs.find(r => r.reg === 0xffffffff && scalarOutputs.get(r.semantic) === type);
export const rasterizerInput = r => !!builtins[r.system];

export function signature(chunk, packed, pixelOutput = false, stride = 6) {
  check(chunk && chunk.length >= 2 && chunk[1] === 8 && 2 + chunk[0] * stride <= chunk.length,
    "invalid signature");
  const data = new Uint8Array(chunk.buffer, chunk.byteOffset, chunk.byteLength);
  const registers = [];
  for (let i = 0; i < chunk[0]; i++) {
    const base = 2 + stride * i + (stride > 6 ? 1 : 0);
    if (stride > 6) check(chunk[base-1] === 0, "nonzero signature stream");
    const [name, index, system, type, reg, flags] = chunk.subarray(base, base + 6);
    check(name >= (2 + stride * chunk[0]) * 4, "invalid semantic offset");
    const end = data.indexOf(0, name);
    check(end > name && end - name <= 32, "invalid semantic name");
    const semantic = String.fromCharCode(...data.subarray(name, end)).toUpperCase();
    check(/^[A-Z_][A-Z_0-9]*$/.test(semantic), "invalid semantic");
    const mask = flags & 255;
    const width = packed ? 32 - Math.clz32(mask) : [0, 1, 3, 7, 15].indexOf(mask);
    const r = {semantic, index, reg, width, system};
    if (reg === 0xffffffff) {
      check(pixelOutput && !system && !index && width === 1 && scalarOutputs.has(semantic) &&
        type === (semantic === "SV_COVERAGE" ? 1 : 3), "invalid scalar output");
    } else {
      check(reg < 32 && width > 0 && width <= 4 && type >= 1 && type <= 3, "unsupported signature element");
    }
    if (system) {
      check(systemNames[system] === semantic && (system === 2 || system === 3 || index === 0),
        "invalid system semantic");
      check(system <= 3 ? type === 3 : type === 1 && mask === 1, "invalid system type");
    }
    // Pack mixed nointerpolation registers as raw bits. WGSL requires
    // integer varyings to be flat, with identical types at both stages.
    if (type !== 3 && ![6,7,8,9,10].includes(system)) r.type = packed || type === 1 ? "u32" : "i32";
    const prior = registers.find(o => register(o) === register(r));
    if (prior) {
      check(packed && prior.system === system && (!system || system === 2 || system === 3) &&
        !(packed.get(reg) & mask), "unsupported signature element");
      prior.width = Math.max(prior.width, width);
      if (r.type) prior.type = r.type;
    } else {
      registers.push(r);
    }
    if (packed) packed.set(reg, (packed.get(reg) || 0) | mask);
  }
  return registers;
}

// Interpolation is declared on the pixel shader only. WebGPU requires
// matching annotations on both sides of the inter-stage interface.
export const interpolationModes = ["", "flat", "", "perspective, centroid",
  "linear", "linear, centroid", "perspective, sample", "linear, sample"];

export function member(r, input, vertex, interpolation, dual = false) {
  let attr = "@location(" + r.reg + ")", type = vector(r.width,r.type);
  if (r.reg === 0xffffffff) {
    check(!input && !vertex, "unsupported output stage");
    attr = r.semantic === "SV_COVERAGE" ? "@builtin(sample_mask)" : "@builtin(frag_depth)";
  } else if (rasterizerInput(r)) {
    if (r.system === 1) {
      check(input !== vertex && r.width === 4, "unsupported position");
    } else {
      check(input && vertex === (r.system === 6 || r.system === 8), "unsupported system value");
      type = r.system === 9 ? "bool" : "u32";
    }
    attr = "@builtin(" + builtins[r.system] + ")";
  } else if (dual) {
    attr = "@location(0) @blend_src(" + r.reg + ")";
  } else if (input !== vertex) {
    const mode = r.type ? "flat" : interpolationModes[interpolation?.[r.reg]];
    if (mode) attr += " @interpolate(" + mode + ")";
  }
  return attr + " r" + register(r) + ": " + type + ",";
}

export function linkVertexOutputs(vertex, pixel) {
  if (!pixel.interpolation?.some(mode => interpolationModes[mode])) return;
  return vertex.wgsl.replace(/struct Out \{[^}]+\}/, [
    "struct Out {", ...vertex.outputs.map(r => member(r, false, true, pixel.interpolation)), "}",
  ].join("\n"));
}

// D3D chooses between MRT and dual-source blending at draw time. The
// same two SV_Target outputs can serve either role, in either signature order.
export function linkPixelOutputs(pixel, blend) {
  if (!blend || ![blend.color, blend.alpha].some(c =>
    c.srcFactor?.includes("src1") || c.dstFactor?.includes("src1"))) return;
  const colors = pixel.outputs.filter(r => r.reg !== 0xffffffff);
  check(colors.length === 2 && colors.every(r => r.reg <= 1 && !r.type && r.width === colors[0].width),
    "invalid dual-source targets");
  return "enable dual_source_blending;\n" + pixel.wgsl.replace(/struct Out \{[^}]+\}/, [
    "struct Out {", ...pixel.outputs.map(r => member(r, false, false, undefined, true)), "}",
  ].join("\n"));
}

export function expand(r) {
  const name = "input.r" + register(r);
  if (r.system === 9) return "bitcast<vec4f>(vec4u(select(0u, 0xffffffffu, " + name + "), 0u, 0u, 0u))";
  if (r.system !== 1 && rasterizerInput(r)) return "bitcast<vec4f>(vec4u(" + name + ", 0u, 0u, 0u))";
  if (r.type) {
    const values = [name, ...["0", "0", "0", "1"].slice(r.width)];
    return "bitcast<vec4f>(" + vector(4,r.type) + "(" + values.join(", ") + "))";
  }
  return r.width === 4 ? name : "vec4f(" + name + ", " + ["", "0., 0., 1.", "0., 1.", "1."][r.width] + ")";
}

export function outputValue(r) {
  const value = "o" + register(r) + "." + lanes.slice(0, r.width);
  return "output.r" + register(r) + " = " + (r.type ? "bitcast<" + vector(r.width,r.type) + ">(" + value + ")" : value) + ";";
}
