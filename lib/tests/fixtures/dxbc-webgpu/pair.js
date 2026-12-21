// SPDX-License-Identifier: MIT
import {translateSm4,linkVertexOutputs} from "/graphics/sm4.js";
import {checkTranslation} from "/graphics/stage-contract.js";

export function compilePair(vertex,fragment) {
  const vs=translateSm4("vertex",new Uint8Array(vertex));
  const ps=translateSm4("pixel",new Uint8Array(fragment));
  checkTranslation("vertex",vs);
  checkTranslation("pixel",ps);
  if (vs.samplesTexture || ps.samplesTexture) throw Error("Unexpected shader texture");
  return {
    vertex:linkVertexOutputs(vs,ps) ?? vs.wgsl, fragment:ps.wgsl,
    vertexBytes:vs.uniformBytes, fragmentBytes:ps.uniformBytes, targets:ps.outputs.length,
  };
}
