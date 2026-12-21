// SPDX-License-Identifier: MIT
// Shader Model 4 and 5 bytecode for the browser device. Decode
// compiled register locations, never source text. Token definitions follow
// the DXBC TPF format used by Wine's vkd3d-shader/tpf.c.
const lanes = "xyzw";
const vector = (n, type = "f32") => n === 1 ? type : "vec" + n + type[0];
function check(ok, reason) {
  if (!ok) throw Error("SM4: " + reason);
}

function container(bytes) {
  check(bytes instanceof Uint8Array && bytes.length >= 32 && !(bytes.length % 4), "invalid byte length");
  const words = new Uint32Array(new Uint8Array(bytes).buffer);
  check(words[0] === 0x43425844 && words[5] === 1 && words[6] === bytes.length &&
    words[7] + 8 <= words.length, "invalid DXBC header");
  const chunks = new Map();
  let previousEnd = 8 + words[7];
  // Offsets in the directory may be unordered. Sorting the local copy
  // permits a single pass over all chunks, including debug metadata.
  for (const offset of words.subarray(8, previousEnd).sort()) {
    const start = offset / 4;
    check(Number.isInteger(start) && start >= previousEnd && start + 2 <= words.length, "chunk offset");
    const end = start + 2 + words[start + 1] / 4;
    check(Number.isInteger(end) && end <= words.length, "chunk bounds");
    previousEnd = end;
    const tag = words[start];
    if (tag === 0x52444853 || tag === 0x58454853 || tag === 0x4e475349 || tag === 0x4e47534f) {
      check(!chunks.has(tag), "duplicate chunk");
      chunks.set(tag, words.subarray(start + 2, end));
    }
  }
  return chunks;
}

function signature(chunk, packed) {
  check(chunk && chunk.length >= 2 && chunk[0] <= (packed ? 64 : 16) && chunk[1] === 8 &&
    2 + chunk[0] * 6 <= chunk.length, "invalid signature");
  const data = new Uint8Array(chunk.buffer, chunk.byteOffset, chunk.byteLength);
  const registers = [];
  for (let i = 0; i < chunk[0]; i++) {
    const base = 2 + 6 * i;
    const [name, index, system, type, reg, flags] = chunk.subarray(base, base + 6);
    const mask = flags & 255;
    // The rasterizer links lanes of physical registers. The compiler may
    // put several semantics in one register, e.g. TEXCOORD1.xy, TEXCOORD2.zw.
    // IA inputs and render targets remain separate signature elements.
    const varying = packed && !system && type === 3;
    const width = varying ? 32 - Math.clz32(mask) : [0, 1, 3, 7, 15].indexOf(mask);
    const prior = registers.find(r => r.reg === reg);
    const generated = (system === 6 || system === 8) && type === 1 && width === 1 && !index;
    check(width > 0 && width <= 4 && ((type === 3 && system <= 1) || generated ||
      (!packed && !system && (type === 1 || type === 2))) && reg < 16 && index < 32 &&
      (!prior || (varying && !prior.system && !(packed.get(reg) & mask))) &&
      name >= (2 + 6 * chunk[0]) * 4, "unsupported signature element");
    const end = data.indexOf(0, name);
    check(end > name && end - name <= 32, "invalid semantic name");
    const semantic = String.fromCharCode(...data.subarray(name, end)).toUpperCase();
    check(/^[A-Z_][A-Z_0-9]*$/.test(semantic), "invalid semantic");
    if (generated) check(semantic === (system === 6 ? "SV_VERTEXID" : "SV_INSTANCEID"), "invalid system semantic");
    if (packed) packed.set(reg, (packed.get(reg) || 0) | mask);
    if (prior) prior.width = Math.max(prior.width, width);
    else registers.push({semantic, index, reg, width, system,
      ...(!system && type !== 3 ? {type:type === 1 ? "u32" : "i32"} : {})});
  }
  return registers;
}

// D3DGetInputSignatureBlob strips both the shader code and its outputs.
// Such a blob can describe an input layout, but cannot create a shader.
export function inputSignatureBlob(bytes) {
  const chunks = container(bytes);
  if (chunks.has(0x52444853) || chunks.has(0x58454853)) return;
  return signature(chunks.get(0x4e475349));
}

// D3D declares interpolation on the pixel shader only. WebGPU requires
// matching annotations on both sides of the inter-stage interface.
const interpolationModes = ["", "flat", "", "perspective, centroid",
  "linear", "linear, centroid", "perspective, sample", "linear, sample"];

function member(r, input, vertex, interpolation) {
  let attr = "@location(" + r.reg + ")";
  if (r.system === 6 || r.system === 8) {
    check(input && vertex, "unsupported system value");
    return "@builtin(" + (r.system === 6 ? "vertex_index" : "instance_index") + ") r" + r.reg + ": u32,";
  }
  if (r.system === 1) {
    check(input !== vertex && r.semantic === "SV_POSITION" && r.index === 0 && r.width === 4,
      "unsupported system value");
    attr = "@builtin(position)";
  } else if (interpolationModes[interpolation?.[r.reg]]) {
    attr += " @interpolate(" + interpolationModes[interpolation[r.reg]] + ")";
  }
  return attr + " r" + r.reg + ": " + vector(r.width,r.type) + ",";
}

export function linkVertexOutputs(vertex, pixel) {
  if (!pixel.interpolation?.some(mode => interpolationModes[mode])) return;
  return vertex.wgsl.replace(/struct Out \{[^}]+\}/, [
    "struct Out {", ...vertex.outputs.map(r => member(r, false, true, pixel.interpolation)), "}",
  ].join("\n"));
}

function expand(r) {
  const name = "input.r" + r.reg;
  if (r.system === 6 || r.system === 8) return "bitcast<vec4f>(vec4u(" + name + ", 0u, 0u, 0u))";
  if (r.type) {
    const values = [name, ...["0", "0", "0", "1"].slice(r.width)];
    return "bitcast<vec4f>(" + vector(4,r.type) + "(" + values.join(", ") + "))";
  }
  return r.width === 4 ? name : "vec4f(" + name + ", " + ["", "0., 0., 1.", "0., 1.", "1."][r.width] + ")";
}

export function translateSm4(stage, bytes) {
  const chunks = container(bytes);
  const interstage = new Map();
  const inputs = signature(chunks.get(0x4e475349), stage === "pixel" && interstage);
  const outputs = signature(chunks.get(0x4e47534f), stage === "vertex" && interstage);
  const extended = chunks.has(0x58454853); // SHEX holds the SM5 token stream.
  check(!extended || !chunks.has(0x52444853), "multiple shader streams");
  const code = chunks.get(extended ? 0x58454853 : 0x52444853), vertex = stage === "vertex";
  check((vertex || stage === "pixel") && code && code.length >= 3 && code[1] === code.length &&
    (code[0] >>> 16) === (vertex ? 1 : 0) && (extended ? [0x50] : [0x40, 0x41]).includes(code[0] & 0xffff), "stage or version");
  check(vertex ? outputs.some(r => r.system === 1) :
    outputs.length && outputs.every(r => r.semantic === "SV_TARGET" && r.index === r.reg && r.reg < 8),
    "missing position or color output");

  const body = [], declarations = new Map(), written = new Map(), interpolation = [], branches = [];
  let p = 2, end, temps = 0, constants = 0, result = 0, returned = false;
  // Match the order of DCL_CONSTANT_BUFFER in the draw snapshot. This
  // keeps sparse D3D register numbers independent of WebGPU binding limits.
  const buffers = new Map();
  const textures = new Map(), samplers = new Set();
  const textureSlots = [], samplerSlots = [];
  const functions = new Map();
  function call(name, declaration, ...args) {
    functions.set(name, "fn " + name + declaration);
    return name + "(" + args.join(", ") + ")";
  }
  const word = () => {
    check(p < end, "truncated operand");
    return code[p++];
  };
  function operand(dest, integerNegate = false) {
    const token = word(), dimension = token & 3, mode = token >>> 2 & 3;
    const type = token >>> 12 & 255, indices = token >>> 20 & 3;
    check(!(token & 0x7fc00000), "relative addressing");
    let extension = token >>> 31 ? word() : 0;
    if (integerNegate) {
      check(extension === 0x41, "integer operand modifier");
      extension = 0;
    }
    check(!extension || (!dest && [0x41, 0x81, 0xc1].includes(extension)), "operand modifier");
    if (type === 4) {
      check(!dest && !indices && (dimension === 1 || dimension === 2), "immediate constant");
      const values = [];
      for (let i = 0; i < (dimension === 1 ? 1 : 4); i++) {
        const bits = word();
        // A literal register may carry any 32 bits. Avoid creating a
        // non-finite float or losing negative zero during WGSL constant evaluation.
        values.push(bits === 0x80000000 || (bits & 0x7f800000) === 0x7f800000 ?
          call("rawFloat", "(bits: u32) -> f32 { return bitcast<f32>(bits); }", bits + "u") :
          "bitcast<f32>(" + bits + "u)");
      }
      return modify("vec4f(" + values.join(", ") + ")", extension);
    }
    check(dimension === 2 && indices === (type === 8 ? 2 : 1), "register indexing");
    const index = word();
    let name;
    if (type === 8) {
      const row = word();
      const buffer = buffers.get(index);
      check(!dest && buffer && row < buffer.rows, "unbound constants");
      name = "cb[" + (buffer.base + row) + "]";
    } else if (type === 0) {
      check(index < temps, "temporary register");
      name = "r" + index;
    } else if (type === 1) {
      check(!dest && declarations.has("v" + index), "input register");
      name = "v" + index;
    } else {
      check(type === 2 && declarations.has("o" + index), "output register");
      name = "o" + index;
    }
    if (dest) {
      const mask = token >>> 4 & 15;
      check(mode === 0 && mask, "destination mask");
      written.set(name, (written.get(name) ?? 0) | mask);
      return {name, mask};
    }
    check(mode === 1 || mode === 2, "source swizzle");
    let swizzle = "";
    for (let i = 0; i < 4; i++) swizzle += lanes[token >>> (4 + (mode === 2 ? 0 : i * 2)) & 3];
    return modify(name + "." + swizzle, extension);
  }
  function modify(expr, flags) {
    if (flags & 128) expr = "abs(" + expr + ")";
    return flags & 64 ? "(-" + expr + ")" : expr;
  }
  const source = () => operand(false);
  const signedSource = () => "bitcast<vec4i>(" + uintSource(false, true) + ")";
  function uintSource(scalar, signed = false) {
    // Integer immediates can be NaNs as floats. A constant float bitcast
    // would be rejected by WGSL before a bounds check could run.
    const token = code[p];
    if (token === 0x4001 || (!scalar && token === 0x4002)) {
      word();
      const values = Array.from({length:token === 0x4001 ? 1 : 4}, () => word() + "u");
      return "vec4u(" + values.join(", ") + ")";
    }
    if (signed && token >>> 31) return "(vec4u(0u) - bitcast<vec4u>(" + operand(false, true) + "))";
    check(!(token >>> 31) && (!scalar || (token & 15) === 10), "unsigned source operand");
    return "bitcast<vec4u>(" + source() + ")";
  }
  function resource(dimension) {
    const token = word(), t = word();
    check((token & ~0xff0) === 0x107006 && textures.has(t), "texture operand");
    check(!dimension || dimension === (textures.get(t) === "3d" ? 5 : 3), "texture dimension modifier");
    if (!textureSlots.includes(t)) textureSlots.push(t);
    check(textureSlots.length <= 16, "texture binding limit");
    let components = "";
    for (let i = 0; i < 4; i++) components += lanes[token >>> (4 + i * 2) & 3];
    return {t, components, width:textures.get(t) === "3d" ? 3 : 2};
  }
  let queriesTexture = false, conditionalDerivatives = false;
  function texelOffset(controls, width) {
    if (!controls) return "";
    // SM4 AOFFIMMI encodes three signed 4-bit offsets starting at bit 9.
    const values = [9, 13, 17].map(shift => (controls << (28 - shift)) >> 28);
    check(width === 3 || !values[2], "offset dimension");
    return "vec" + width + "i(" + values.slice(0, width).join(", ") + ")";
  }
  function arithmetic(op, token, controls, dimension) {
    switch (op) {
      case 45: case 61: { // LD and RESINFO address a view without using a sampler.
        const input = uintSource(op === 61);
        const {t, components, width} = resource(dimension);
        const id = "q" + result, image = "image" + t;
        const addr = id + "a", levels = id + "n", valid = id + "ok", mip = id + "m", size = id + "d";
        const dim = "vec" + width, coords = addr + "." + lanes.slice(0, width);
        const level = addr + (op === 45 ? ".w" : ".x");
        let count = "textureNumLevels(" + image + ")";
        if (op === 61) {
          // The fallback texture for a null SRV is 1x1 and must report zero levels.
          queriesTexture = true;
          count = "select(0u, " + count + ", (boundViews & " + (1 << textureSlots.indexOf(t)) + "u) != 0u)";
        }
        // WebGPU may clamp out-of-bounds reads. Issue only valid operations
        // and explicitly return zero for invalid mip levels and coordinates.
        body.push(
          "let " + addr + " = " + input + ";",
          "let " + levels + " = " + count + ";",
          "let " + valid + " = " + level + " < " + levels + ";",
          "let " + mip + " = select(0u, " + level + ", " + valid + ");",
          "let " + size + " = select(" + dim + "u(0u), textureDimensions(" + image + ", " + mip + "), " + valid + ");",
        );
        if (op === 45) {
          const offset = texelOffset(controls, width);
          const address = offset ? id + "p" : coords;
          // Test the displaced coordinate, including negative results, before
          // issuing the load. A D3D out-of-bounds load must return zero.
          if (offset) body.push("let " + address + " = " + dim + "u(" + dim + "i(" + coords + ") + " + offset + ");");
          body.push("let " + id + "in = all(" + address + " < " + size + ");");
          const pos = "select(" + dim + "u(0u), " + address + ", " + id + "in)";
          return "select(vec4f(0.), textureLoad(" + image + ", " + dim + "i(" + pos + "), i32(" + mip + ")), " +
            id + "in)." + components;
        }
        const mode = token >>> 11 & 3;
        check(mode !== 3, "resinfo return type");
        const args = (width === 2 ? ", 0u, " : ", ") + levels;
        const info = "vec4u(" + size + args + ")";
        const value = mode === 2 ? "bitcast<vec4f>(" + info + ")" :
          mode === 1 ? "vec4f(" + dim + "f(1.) / " + dim + "f(" + size + "), " +
            (width === 2 ? "0., " : "") + "f32(" + levels + "))" : "vec4f(" + info + ")";
        return value + "." + components;
      }
      case 69: case 72: case 73: case 74: { // SAMPLE, SAMPLE_L, SAMPLE_D, SAMPLE_B
        if ((op === 69 || op === 74) && branches.length) conditionalDerivatives = true;
        const uv = source();
        const {t, components, width} = resource(dimension);
        check(word() === 0x106000, "sample operands");
        const s = word();
        check(samplers.has(s), "sample operands");
        if (!samplerSlots.includes(s)) samplerSlots.push(s);
        const suffix = "." + lanes.slice(0, width);
        const args = ["image" + t, "sampler" + s, uv + suffix];
        const method = {69:"textureSample", 72:"textureSampleLevel", 73:"textureSampleGrad", 74:"textureSampleBias"}[op];
        if (op === 72 || op === 74) args.push(source() + ".x");
        if (op === 73) args.push(source() + suffix, source() + suffix);
        if (controls) args.push(texelOffset(controls, width));
        return method + "(" + args.join(", ") + ")." + components;
      }
      case 0: return source() + " + " + source();
      case 1: case 30: case 60: case 87: { // AND, IADD, OR, XOR
        const operator = {1:" & ",30:" + ",60:" | ",87:" ^ "}[op];
        return "bitcast<vec4f>(" + uintSource(false, op === 30) + operator + uintSource(false, op === 30) + ")";
      }
      case 11: case 12: case 122: case 123: case 124: case 125: {
        check(!vertex && (op < 122 || extended), "pixel derivative instruction");
        if (branches.length) conditionalDerivatives = true;
        const fn = {11:"dpdx",12:"dpdy",122:"dpdxCoarse",123:"dpdxFine",124:"dpdyCoarse",125:"dpdyFine"}[op];
        return fn + "(" + source() + ")";
      }
      case 32: case 39: // IEQ, INE
        return "bitcast<vec4f>(select(vec4u(0u), vec4u(0xffffffffu), " +
          uintSource(false,true) + (op === 32 ? " == " : " != ") + uintSource(false,true) + "))";
      case 33: case 34: // IGE, ILT
        return "bitcast<vec4f>(select(vec4u(0u), vec4u(0xffffffffu), bitcast<vec4i>(" +
          uintSource(false,true) + (op === 33 ? ") >= " : ") < ") + "bitcast<vec4i>(" + uintSource(false,true) + ")))";
      case 27: case 28: { // FTOI, FTOU saturate after truncation, NaNs map to zero.
        const signed = op === 27;
        const cast = signed ? "vec4i" : "vec4u", limit = signed ? "2147483648" : "4294967296";
        const max = signed ? "0x7fffffffi" : "0xffffffffu";
        return call(signed ? "asSigned" : "asUnsigned", "(v: vec4f) -> vec4f {\n" +
          "  let value = select(vec4f(0.), v, v == v);\n" +
          "  return bitcast<vec4f>(select(" + cast + "(value), " + cast + "(" + max + "), value >= vec4f(" + limit + ".)));\n}",
          source());
      }
      case 35: case 82: { // IMAD, UMAD use the low word of the product.
        const a = () => uintSource(false, op === 35);
        return "bitcast<vec4f>(" + a() + " * " + a() + " + " + a() + ")";
      }
      case 36: case 37: case 83: case 84: {
        const arg = op < 83 ? signedSource : () => uintSource(false);
        const fn = op === 36 || op === 83 ? "max" : "min";
        return "bitcast<vec4f>(" + fn + "(" + arg() + ", " + arg() + "))";
      }
      case 40: return "bitcast<vec4f>(vec4u(0u) - " + uintSource(false,true) + ")";
      case 41: case 42: case 85: { // ISHL, ISHR, USHR
        const a = op === 42 ? signedSource() : uintSource(false, op === 41);
        return "bitcast<vec4f>(" + a + (op === 41 ? " << " : " >> ") +
          "(" + uintSource(false) + " & vec4u(31u)))";
      }
      case 43: return "vec4f(" + signedSource() + ")";
      case 14: return source() + " / " + source();
      case 15: case 16: case 17: {
        const suffix = "." + lanes.slice(0, op - 13);
        return "vec4f(dot(" + source() + suffix + ", " + source() + suffix + "))";
      }
      case 24: case 29: case 49: case 57: { // EQ, GE, LT, NE produce all bits set for true.
        const test = {24:"==", 29:">=", 49:"<", 57:"!="}[op];
        const a = source(), b = source();
        return "bitcast<vec4f>(select(vec4u(0u), vec4u(0xffffffffu), " + a + " " + test + " " + b + "))";
      }
      case 25: return "exp2(" + source() + ")";
      case 26: return "fract(" + source() + ")";
      case 47: return "log2(" + source() + ")";
      case 50: return source() + " * " + source() + " + " + source();
      case 51: case 52: return (op === 51 ? "min(" : "max(") + source() + ", " + source() + ")";
      case 54: return source();
      case 55: { // MOVC tests each lane's bits, including negative zero.
        const condition = uintSource(false), yes = source(), no = source();
        return "select(" + no + ", " + yes + ", " + condition + " != vec4u(0u))";
      }
      case 56: return source() + " * " + source();
      case 59: return "bitcast<vec4f>(~" + uintSource(false) + ")";
      case 64: return "round(" + source() + ")";
      case 65: return "floor(" + source() + ")";
      case 66: return "ceil(" + source() + ")";
      case 67: return "trunc(" + source() + ")";
      case 68: return "inverseSqrt(" + source() + ")";
      case 75: return "sqrt(" + source() + ")";
      case 79: case 80: // ULT, UGE
        return "bitcast<vec4f>(select(vec4u(0u), vec4u(0xffffffffu), " +
          uintSource(false) + (op === 79 ? " < " : " >= ") + uintSource(false) + "))";
      case 86: return "vec4f(" + uintSource(false) + ")";
      case 129: return "vec4f(1.) / " + source();
      case 130: // Store the half in bits [15:0] of each 32-bit lane.
        return call("toHalf", `(v: vec4f) -> vec4f {
  let lo = pack2x16float(v.xy);
  let hi = pack2x16float(v.zw);
  return bitcast<vec4f>(vec4u(lo & 65535u, lo >> 16u, hi & 65535u, hi >> 16u));
}`, source());
      case 131:
        return call("fromHalf", `(v: vec4u) -> vec4f {
  return vec4f(unpack2x16float((v.x & 65535u) | (v.y << 16u)),
    unpack2x16float((v.z & 65535u) | (v.w << 16u)));
}`, uintSource(false));
      case 134: case 135: case 136: case 137: case 141: {
        const fn = {134:"countOneBits",135:"countLeadingZeros",136:"countTrailingZeros",137:"countLeadingZeros",141:"reverseBits"}[op];
        const bits = uintSource(false,op === 137);
        if (op === 134 || op === 141) return "bitcast<vec4f>(" + fn + "(" + bits + "))";
        // FIRSTBIT_HI/SHI count from the MSB. All three return -1 on no match.
        const value = op === 137 ? "select(v, ~v, v >= vec4u(0x80000000u))" : "v";
        return call("firstBit" + op, "(v: vec4u) -> vec4f {\n  let n = " + fn + "(" + value + ");\n" +
          "  return bitcast<vec4f>(select(n, vec4u(0xffffffffu), n == vec4u(32u)));\n}", bits);
      }
      case 138: case 139: case 140: { // UBFE, IBFE, BFI have per-lane offsets and widths.
        const insert = op === 140, ty = op === 139 ? "vec4i" : "vec4u";
        const args = [uintSource(false), uintSource(false), op === 139 ? signedSource() : uintSource(false)];
        if (insert) args.push(uintSource(false));
        const components = Array.from(lanes, c => (insert ? "insertBits(base." + c + ", " : "extractBits(") +
          "v." + c + ", offset." + c + " & 31u, width." + c + " & 31u)");
        return call("field" + op, "(width: vec4u, offset: vec4u, v: " + ty +
          (insert ? ", base: vec4u" : "") + ") -> vec4f {\n  return bitcast<vec4f>(" +
          ty + "(\n    " + components.join(",\n    ") + "));\n}", ...args);
      }
      default: throw Error("SM4: unsupported arithmetic opcode " + op);
    }
  }
  function assign({name, mask}, expr, suffix="") {
    if (mask === 15) body.push(name + " = " + expr + ";");
    else {
      // Capture source lanes before a masked write updates the same register.
      const tmp = "t" + result + suffix;
      body.push("let " + tmp + " = " + expr + ";");
      for (let i = 0; i < 4; i++)
        if (mask & (1 << i)) body.push(name + "." + lanes[i] + " = " + tmp + "." + lanes[i] + ";");
    }
  }
  // DXBC reads all sources before either destination is updated. This
  // matters for e.g. udiv r0.x, r0.y, r0.x, r0.y.
  function paired(op, token) {
    const destination = () => code[p] === 0xd000 ? (word(), null) : operand(true);
    const first = destination(), second = destination();
    check(first || second, "missing destinations");
    const index = ++result;
    function capture(id, expr) {
      body.push("let " + id + index + " = " + expr + ";");
      return id + index;
    }
    if (op === 77) {
      const angle = capture("angle", source());
      const trig = fn => token & 0x2000 ? "saturate(" + fn + "(" + angle + "))" : fn + "(" + angle + ")";
      if (first) assign(first, trig("sin"), "s");
      if (second) assign(second, trig("cos"), "c");
      return;
    }
    if (op === 142) {
      const test = capture("test", uintSource(false) + " != vec4u(0u)");
      const a = capture("a", source()), b = capture("b", source());
      if (first) assign(first, "select(" + a + ", " + b + ", " + test + ")", "a");
      if (second) assign(second, "select(" + b + ", " + a + ", " + test + ")", "b");
      return;
    }
    const a = capture("a", uintSource(false, op === 38)), b = capture("b", uintSource(false, op === 38));
    if (op === 78) {
      const zero = capture("zero", b + " == vec4u(0u)");
      const divisor = capture("divisor", "select(" + b + ", vec4u(1u), " + zero + ")");
      const div = sym => "bitcast<vec4f>(select(" + a + sym + divisor + ", vec4u(0xffffffffu), " + zero + "))";
      if (first) assign(first, div(" / "), "q");
      if (second) assign(second, div(" % "), "r");
      return;
    }
    if (first) {
      // A 32x32 product fits in four 16x16 products with two carries.
      // Correct the unsigned high word for signed inputs (IMUL).
      const hi = call("mulHigh", `(a: vec4u, b: vec4u) -> vec4u {
  let a0 = a & vec4u(65535u);
  let b0 = b & vec4u(65535u);
  let a1 = a >> vec4u(16u);
  let b1 = b >> vec4u(16u);
  let cross = a1 * b0 + ((a0 * b0) >> vec4u(16u));
  let carry = (a0 * b1 + (cross & vec4u(65535u))) >> vec4u(16u);
  return a1 * b1 + (cross >> vec4u(16u)) + carry;
}`, a, b);
      const adjust = (x, y) => " - select(vec4u(0u), " + y + ", " + x + " >= vec4u(0x80000000u))";
      assign(first, "bitcast<vec4f>(" + hi + (op === 38 ? adjust(a,b) + adjust(b,a) : "") + ")", "h");
    }
    if (second) assign(second, "bitcast<vec4f>(" + a + " * " + b + ")", "l");
  }
  while (p < code.length) {
    const token = code[p], op = token & 0x7ff;
    const size = (token >>> 24) & 127;
    check(size && size <= code.length - p, "instruction length");
    end = p++ + size;
    let controls = 0, dimension = 0, returnType = 0;
    if (token >>> 31) {
      check([45, 69, 72, 73, 74].includes(op) || (extended && op === 61), "extended instruction");
      // SM5 can chain resource dimension and return type after AOFFIMMI.
      // Validate both against the declaration before consuming any operands.
      let next;
      do {
        next = word();
        const field = next & 0x7fffffff;
        if (extended && (field & 63) === 2) {
          check(!dimension && [3,5].includes(field >>> 6), "texture dimension modifier");
          dimension = field >>> 6;
        } else if (extended && (field & 63) === 3) {
          check(!returnType && (field >>> 6) === 0x5555, "texture return type modifier");
          returnType = field >>> 6;
        } else {
          check(!controls && op !== 61 && (field & ~0x1ffe00) === 1 &&
            (extended || !(next >>> 31)), "texel offset modifier");
          controls = field;
        }
      } while (next >>> 31);
    }
    if (op === 88) { // DCL_RESOURCE_TEXTURE2D / TEXTURE3D, float return type
      check(!vertex && !result && (token===0x04001858 || token===0x04002858) &&
        word()===0x107000, "texture declaration");
      const slot = word();
      check(slot < 128 && !textures.has(slot) && word() === 0x5555, "texture declaration");
      textures.set(slot,token===0x04002858 ? "3d" : "2d");
    } else if (op === 90) { // DCL_SAMPLER, default mode
      check(!vertex && !result && token === 0x0300005a && word() === 0x106000, "sampler declaration");
      const slot = word();
      check(slot < 16 && !samplers.has(slot), "sampler declaration");
      samplers.add(slot);
    } else if (op === 89) {
      check(!result && !(token & 0xfff000) && word() === 0x208e46, "constant buffer declaration");
      const slot = word(), rows = word();
      check(slot < 14 && !buffers.has(slot), "constant buffer declaration");
      check(rows && rows <= 4096 - constants, "constant buffer size");
      buffers.set(slot, {base:constants, rows});
      constants += rows;
    } else if ([95, 96, 98, 100, 101, 103].includes(op)) {
      const input = op < 101, system = op === 103 || op === 100 || op === 96;
      const desc = word(), index = word(), name = (input ? "v" : "o") + index;
      const reg = (input ? inputs : outputs).find(r => r.reg === index);
      const declared = declarations.get(name) || 0, mask = desc >>> 4 & 15;
      const varying = input !== vertex && !system;
      check(!result && reg && !!reg.system === system && (!declared || (varying && !(declared & mask))) &&
        (desc & ~0xf0) === (input ? 0x101002 : 0x102002) &&
        mask && !(mask >>> reg.width) && (!varying || !(mask & ~interstage.get(index))), "register declaration");
      if (system) check(word() === reg.system &&
        (op === 96 ? reg.system === 6 || reg.system === 8 : reg.system === 1), "unsupported system register");
      if (input) {
        check(vertex ? op === 95 || op === 96 : op === 98 || op === 100, "input stage");
        if (!vertex) {
          const mode = token >>> 11 & 15;
          check(system ? mode === 4 : mode > 0 && mode < interpolationModes.length, "pixel interpolation");
          check(!declared || mode === (interpolation[index] ?? 2), "conflicting packed interpolation");
          if (!system && mode !== 2) interpolation[index] = mode;
        }
      }
      declarations.set(name, declared | mask);
    } else if (op === 104) {
      check(!result && !temps, "temporary declaration");
      temps = word();
      check(temps <= 4096, "temporary count");
    } else if (op === 106) {
      check(!result && !(token & 0xfff000), "global flags");
    } else if (op === 48) {
      check(!(token & 0xfff800), "loop instruction");
      result++;
      branches.push({loop:true});
      body.push("loop {");
    } else if (op === 2 || op === 3) {
      const loop = branches.findLast(branch => branch.loop);
      check(loop && !(token & (op === 3 ? 0xfbf800 : 0xfff800)), "break outside loop");
      if (!loop.exits) loop.exits = new Map(written);
      else for (const [name, mask] of loop.exits) loop.exits.set(name, mask & (written.get(name) ?? 0));
      body.push(op === 2 ? "break;" :
        "if (" + uintSource(true) + ".x " + (token & 0x40000 ? "!=" : "==") + " 0u) { break; }");
    } else if (op === 22) {
      const loop = branches.pop();
      check(loop?.loop && loop.exits && !(token & 0xfff800), "unmatched or non-exiting loop");
      written.clear();
      for (const [name, mask] of loop.exits) written.set(name, mask);
      body.push("}");
    } else if (op === 31) { // IF_Z / IF_NZ
      check(!(token & 0xfbf800), "if instruction");
      result++;
      branches.push({before:new Map(written)});
      body.push("if (" + uintSource(true) + ".x " + (token & 0x40000 ? "!=" : "==") + " 0u) {");
    } else if (op === 18 || op === 21) {
      const branch = branches.at(-1);
      check(branch && !branch.loop && !(token & 0xfff800), "unmatched branch");
      if (op === 18) {
        check(!branch.then, "duplicate else");
        branch.then = new Map(written);
        written.clear();
        for (const [name, mask] of branch.before) written.set(name, mask);
        body.push("} else {");
      } else {
        branches.pop();
        // An output is definitely written only on paths that both assign it.
        for (const [name, mask] of written) written.set(name, mask & ((branch.then ?? branch.before).get(name) ?? 0));
        body.push("}");
      }
    } else if (op === 58) {
      check(!(token & 0xfff800), "nop flags");
    } else if ([38,77,78,81,142].includes(op)) { // IMUL, SINCOS, UDIV, UMUL, SWAPC
      check(!(token & (op === 77 ? 0xffd800 : 0xfff800)), "paired instruction flags");
      paired(op, token);
    } else if (op === 13) { // DISCARD_Z / DISCARD_NZ test a 32-bit lane, not a float.
      check(!vertex && !(token & 0xfbf800), "discard instruction");
      result++;
      const test = token & 0x40000 ? "!=" : "==";
      body.push("if (bitcast<u32>(" + source() + ".x) " + test + " 0u) { discard; }");
    } else if (op === 62) {
      check(!branches.length && end === code.length, "nonterminal return");
      returned = true;
    } else {
      check(!(token & (op === 61 ? 0xffe000 : 0xffd800)), "arithmetic flags");
      result++;
      const destination = operand(true);
      let expr = arithmetic(op, token, controls, dimension);
      if (token & 0x2000) expr = "saturate(" + expr + ")";
      assign(destination, expr);
    }
    check(p === end, "instruction operands");
  }
  check(returned && outputs.every(r => {
    const mask = vertex ? interstage.get(r.reg) : (1 << r.width) - 1;
    return (written.get("o" + r.reg) & mask) === mask;
  }),
    "incomplete shader");
  const wgsl = [
    // Keep the implicit LOD requested by DXBC even in varying control flow.
    // Derivatives are undefined where adjacent lanes diverge in this case.
    ...(conditionalDerivatives ? ["diagnostic(off, derivative_uniformity);"] : []),
    ...functions.values(),
    ...(queriesTexture ? ["override boundViews: u32 = 65535u;"] : []),
    ...textureSlots.map((slot, i) => "@group(0) @binding(" + (2+i*2) + ") var image" + slot + ": texture_" + textures.get(slot) + "<f32>;"),
    ...samplerSlots.map((slot, i) => "@group(0) @binding(" + (3+i*2) + ") var sampler" + slot + ": sampler;"),
    constants ? "@group(0) @binding(" + (vertex ? 0 : 1) + ") var<uniform> cb: array<vec4f," + constants + ">;" : "",
    ...(inputs.length ? ["struct In {", ...inputs.map(r => member(r, true, vertex, interpolation)), "}"] : []),
    "struct Out {", ...outputs.map(r => member(r, false, vertex)), "}",
    (vertex ? "@vertex" : "@fragment") + " fn main(" + (inputs.length ? "input: In" : "") + ") -> Out {",
    ...inputs.map(r => "let v" + r.reg + " = " + expand(r) + ";"),
    ...Array.from({length:temps}, (_, i) => "var r" + i + ": vec4f;"),
    ...outputs.map(r => "var o" + r.reg + ": vec4f;"),
    ...body,
    "var output: Out;",
    ...outputs.map(r => {
      const value = "o" + r.reg + "." + lanes.slice(0, r.width);
      return "output.r" + r.reg + " = " + (r.type ? "bitcast<" + vector(r.width,r.type) + ">(" + value + ")" : value) + ";";
    }),
    "return output;", "}",
  ].join("\n");
  return {profile:"sm4", stage, inputs, outputs, uniformBytes:constants * 16,
    ...(interpolation.length ? {interpolation} : {}),
    samplesTexture:!!textureSlots.length, queriesTexture, textureSlots, samplerSlots, textureDimensions:textureSlots.map(slot=>textures.get(slot)), wgsl};
}
