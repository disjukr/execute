// SPDX-License-Identifier: MIT
// Short i386 workloads with deterministic writable data and stack pages.
// No process image, recording, or platform SDK is needed. @ labels encode
// rel8 displacements, ^ the rel32 displacement of a near call and
// & the absolute 32-bit address of an indirect destination.
import {recordSlice} from "./record.mjs";
import {PageSpace} from "../runtime/js/paged.mjs";
import {ABI,PC,MXCSR,FCW,FSW,FTW,LOCK,LOCK_MASK,FRAME_BYTES} from "../runtime/js/flat.mjs";

const start=0x401000n;
const programs={
  // In-place dword updates with a carried flag, disjoint masks,
  // a moving base and a memory countdown at the loop head.
  carrying:"l: 0103 115304 831308 835b0401 1b5308 11430c 49 75 @l",
  toggles:"l: 8323f0 834b0401 315308 81330f00ffff 09530c 215310 49 75 @l",
  updateStream:"again: be00006000 b980020000 l: 830601 3116 83c604 49 75 @l eb @again",
  countMemory:"l: c70310000000 a: ff0b 75 @a 49 75 @l",
  // Stack traffic, one call with callee cleanup, and two-sided branches.
  spill:"l: 89442404 03542404 89542408 33442408 8944240c 0354240c 49 75 @l",
  nested:"l: 52 50 e8 ^fn 01c2 49 75 @l eb @l fn: 55 8bec 53 8b4508 8b5d0c 0fafc3 01d8 5b 5d c20800",
  // Stack-relative arguments read before each PUSH. The two helpers
  // return to different sites in the same caller and clean their arguments.
  member:"l: 52 50 e8 ^method 01c2 49 75 @l eb @l method: 56 8bf3 ff742408 e8 ^first 8b16 ff74240c e8 ^second 8b4604 5e c20800 first: 8b442404 0106 c20400 second: 8b442404 014604 c20400",
  // Two calls to the same channel scaling routine. The inner RET
  // alternates targets and must retain both observations in order.
  blend:"l: 8b0b 8bc1 c1e818 40 8b17 50 e8 ^blend 83c404 8907 01c6 83c304 81fb00086000 75 @l eb @l blend: 55 8bec 53 57 56 8bf2 8b7d08 8bd7 e8 ^scale 8bd8 ba00010000 2bd7 8bce e8 ^scale 01d8 c1e808 25ff00ff00 5e 5f 5b 5d c3 scale: 55 8bec 8bc1 25ff00ff00 0fafc2 5d c3",
  stack:"l: 890424 f6c101 74 @even 89442404 03442404 eb @next even: 89542404 03442404 next: 01542408 8b542408 330424 49 75 @l",
  locals:"l: 8945fc 0355fc 8955f8 f6c102 74 @even 3345f8 8945f4 0355f4 eb @next even: 8b45fc 8b55f8 29c2 next: 49 75 @l",
  // Byte streams, backward dwords, and repeating a 17-byte physical pattern.
  movsb:"l: be00006000 bf00086000 b900080000 f3a4 eb @l",
  backward:"fd l: befc076000 bffc0f6000 b900020000 f3a5 eb @l",
  overlap:"l: be00006000 bf11006000 b900080000 f3a4 eb @l",
  // Overlap within one element and propagation across unaligned elements.
  intra:"l: be00006000 bf01006000 b9e0030000 f3a5 eb @l",
  gap7rev:"fd l: befc0f6000 bff50f6000 b9e0030000 f3a5 eb @l",
  // Direction, width, repeated bytes and a three-element scalar tail.
  stosb:"l: bf00006000 b900100000 f3aa eb @l",
  stosbr:"fd l: bfff0f6000 b900100000 f3aa eb @l",
  stosw:"b834120000 l: bf01006000 b9ff070000 66f3ab eb @l",
  stosdr:"fd b878563412 l: bffc0f6000 b900040000 f3ab eb @l",
  stosdz:"31c0 l: bf00006000 b900040000 f3ab eb @l",
  stoss:"b878563412 l: bf00006000 b903000000 f3ab eb @l",
  // A fixed record, walking source and destination, and narrow operands.
  struct:"l: 8b03 035304 334308 89430c f6c101 74 @even 8b5308 03530c 895310 eb @next even: 8b5304 035310 895308 next: 8913 49 75 @l",
  pointer:"l: 8b06 335604 034608 8917 894704 83c60c 83c708 81fe00046000 72 @next be00006000 bf00086000 next: 49 75 @l",
  bytes:"l: 0fb606 3c61 72 @keep 3c7a 77 @keep 2c20 keep: 8807 46 47 81fe00086000 72 @more be00006000 bf00086000 more: 49 75 @l",
  shorts:"l: 0fb706 663355fc 668917 668945fc 83c602 83c702 81fe00086000 72 @more be00006000 bf00086000 more: 49 75 @l",
  stream:"l: 0fb606 01c2 8807 46 47 49 75 @l",
  // A branch selects which counter to update. Exercise byte, word and
  // dword fields, including a carry into the next arithmetic operation.
  bins:"l: 0fb606 46 3c40 72 @small 66ff0447 eb @next small: fe0447 next: 49 75 @l",
  votes:"l: 0fb606 46 a801 74 @down 011487 eb @next down: 311487 next: 11c2 49 75 @l",
  // Select a field using a chain of unsigned thresholds. The next
  // comparison may need another page, even after a taken branch.
  thresholds:"l: 8b06 3b4704 72 @aa 3b4708 72 @bb 3b470c 72 @cc 035714 eb @go aa: 035718 eb @go bb: 03571c eb @go cc: 035720 eb @go go: 83c604 81fe00086000 72 @more be00006000 more: 49 75 @l",
  // Several tests reach the same checksum update with different
  // pending flag definitions. The update can also fault.
  filters:"l: 035704 83fa03 74 @a 03570c 83fa06 74 @a 035714 83fa0a 74 @a 03571c 83fa0d 74 @a 8b07 01c2 eb @a a: 3316 49 75 @l",
  // The same page is eligible for private reads, but an explicit LOCK
  // and an implicit one on XCHG must keep the ordered path.
  atomic:"l: 0fb606 46 a801 74 @swap f0011487 eb @next swap: 871487 next: 49 75 @l",
  // Copy up to the smaller of available bytes and output capacity.
  // Advance the in-memory cursor and checksum after each copied byte.
  consume:"again: c70600000000 c74604c0000000 bf00086000 b900010000 l: 8b06 3b4604 73 @again 0fb6540610 8817 ff06 015608 47 49 75 @l eb @again",
  // A short update spanning two independent records, followed by
  // a separate block that advances both cursors.
  layers:"l: 8b06 03460c 014704 034608 314708 8b5704 335708 eb @next next: 03da 46 47 81e6ff030000 81ce00006000 81e7ff030000 81cf00086000 49 75 @l",
  // Load the output base from a descriptor, then copy four words in
  // order. Change the source by a byte between rows.
  tiles:"c7430400086000 again: 31d2 b980000000 l: 8b4304 8b3e 01d0 8938 8b7e04 897804 8b7e08 897808 8b7e0c 83c210 49 89780c 75 @l 46 81fe00046000 72 @again be00006000 eb @again",
  // Choose a destination with an input byte before updating its fields.
  scatter:"again: be00006000 b900040000 l: 0fb606 83e07f c1e004 011407 014c0704 31540708 46 49 75 @l eb @again",
  // The sum and sentinel scan each read one dword per trip. The final
  // dword ends on a page boundary.
  sum:"l: 0316 83c604 81fe00106000 72 @l be00006000 eb @l",
  find:"baffffffff c786fc0f0000ffffffff l: 8b06 83c604 39d0 72 @l be00006000 eb @l",
  // Follow next at +16 until a null link or a matching address.
  // Toggle one bit of the key each pass. The long list enters the
  // null test directly. The shorter lists alternate physical pages.
  links:"init: 8d4620 894610 83c620 81fee00f6000 72 @init c7461000000000 bb40086000 l: be00006000 eb @test step: 8b7610 test: 85f6 74 @end 39de 75 @step end: 01f2 83f301 eb @l",
  link2:"c7461000017000 c7051001700000000000 bb00017000 l: be00006000 step: 8b7610 85f6 74 @end 39de 75 @step end: 01f2 83f301 eb @l",
  nodes:"c7461000017000 c7051001700000016000 c7051001600000027000 c7051002700000026000 c7051002600000037000 c7051003700000036000 c7051003600000047000 c7051004700000000000 bb00047000 l: be00006000 step: 8b7610 85f6 74 @end 39de 75 @step end: 01f2 83f301 eb @l",
  // A loaded index selects a fresh record every trip.
  gather:"31f6 l: c1e604 039600006000 139604006000 8bb60c006000 81e6ff000000 49 75 @l",
  // Three observable stores through EDI. A merged proof must account
  // for real overlap before moving the last source read above a store.
  fields:"l: 8b06 334604 8907 8b4608 035604 895704 894708 83c60c 83c70c 81fe00046000 72 @next be00006000 bf00086000 next: 49 75 @l",
  // Independent binary32 inputs. Interleaved integer updates keep
  // live values across expression boundaries and two public labels.
  cells:"c7030000c03f c743040000003f c74308000080bf l: d903 d84b04 40 d84308 d95b0c eb @tail tail: d903 42 d94308 40 dec1 d95b10 49 75 @l",
  // Three separate x87 groups on the first arm. Each of them can
  // update one previously empty cell without shifting the other seven.
  floats:"c7030000c03f c743040000003f c74308000080bf l: d903 d84b04 d84308 d95b0c d903 d84b04 d84308 d95b10 d903 d84b04 d84308 d95b14 eb @tail tail: 49 75 @l",
  // A pair of two-term dot products. The sources are ordinary
  // finite single-precision values. Each iteration writes two words.
  stereo:"c7030000c03f c743040000003f c74308000080bf c7430c00000040 l: d903 d84b04 40 d94308 d84b0c dec1 d91f d94304 d84b08 42 d9430c d80b dec1 d95f04 49 75 @l",
  // A multi-entry loop alternates two integer tails. Convert a
  // center and half-widths to six endpoints. The second case stores,
  // reloads and overwrites stack words within one x87 expression.
  extents:"c7030000c03f c743040000003f c74308000080bf c7430c00008040 c7431000002040 c743140000803e l: d903 d8630c d91f d94304 d86310 d95f04 d94308 d86314 d95f08 d903 d8430c d95f0c d94304 d84310 d95f10 d94308 d84314 d95f14 eb @tail tail: 49 f6c101 74 @a 40 eb @b a: 42 eb @b b: 31c2 eb @l",
  freload:"c7030000c03f c743040000003f c74308000080bf c7430c00008040 c7431000002040 c743140000803e l: d903 d95c2404 d9442404 d84b0c d95c2404 d9442404 d84b08 d95c2408 d9442404 d8442408 d95c240c d944240c d95c2410 d9442408 d95c2414 eb @tail tail: 49 f6c101 74 @a 40 eb @b a: 42 eb @b b: 31c2 eb @l",
  // Sum four squares using register products and popping adds. The
  // final square root also exercises inexact rounding at PC=24.
  fquad:"c7030000c03f c743040000003f c74308000080bf c7430c00000040 l: d903 d8c8 d94304 d8c8 dec1 d94308 d8c8 dec1 d9430c d8c8 dec1 d9fa d95b10 49 75 @l",
  // Fold status into EDX after FCOM, FCOMPP, FTST and FCOMP m32real.
  fcompare:"c7030000c03f c743040000003f c74308000080bf l: d903 d94304 d8d1 dfe0 31c2 ded9 dfe0 31c2 d94308 d9e4 dfe0 31c2 d85b04 dfe0 31c2 49 75 @l",
  // Preserve the last bits of pi and negative zero across binary64
  // transfers. Widen four signed dwords, including INT_MIN/MAX.
  fwide:"c703182d4454 c74304fb210940 c7430800000000 c7430c00000080 l: dd03 dd4308 dd5310 dd5b18 dd5b20 49 75 @l",
  fdwords:"c70300000080 c74304ffffff7f l: db03 db4304 db4308 db430c dd5b10 dd5b18 dd5b20 dd5b28 49 75 @l",
  // FLD m64real and FMULP with a signed integer and 0.5.
  fscaled:"c70300000000 c743040000e03f l: db4308 dd03 dec9 dd5b18 49 75 @l",
  // Read binary64 operands for arithmetic and comparison. The
  // last multiply rounds pi at PC=24, with PE and C1 observable.
  foperand:"c70300000000 c743040000e03f c7430800000000 c7430c000000c0 l: dd03 dc4b08 dc03 dc7308 dd5b10 49 75 @l",
  fdcmp:"c703182d4454 c74304fb210940 c7430800000000 c7430c000000c0 l: dd03 dc5308 dfe0 31c2 dc1b dfe0 31c2 49 75 @l",
  fmixed:"c703182d4454 c74304fb210940 l: d9e8 dc0b dd5b10 49 75 @l",
  // PC=24 with directed rounding. Vary both the sign and input
  // format. Each loop retires the final pop before the next load.
  fdown:"c7037f040000 d92b c7430455555555 c743085555d53f c7430cabaaaa3e l: d9430c dc4b04 dc4304 dc7304 d95b18 49 75 @l",
  fup:"c7037f080000 d92b c74304abaaaa3e c74308cdcc4cbf l: d94304 d94308 d8c9 d8c1 def9 d95b18 49 75 @l",
  ftruncate:"c7037f0c0000 d92b c74304abaaaa3e c74308cdcc4cbf l: d94304 d84b08 d84304 d87308 d95b18 49 75 @l",
  // Change rounding modes around arithmetic, wait for x87 exceptions
  // and restore the saved controls. SSE uses independent masks.
  fcontrol:"c7037f020000 l: d97b04 d92b 9b dd7b08 d96b04 49 75 @l",
  mxcontrol:"c703803f0000 l: 0fae5b08 0fae13 0fae5308 49 75 @l",
  fchange:"c7037f0f0000 c743080000c03f l: d97b04 d94308 d92b db5b10 d96b04 9b 49 75 @l",
  // FLD1, FLDZ, duplicate, change signs, exchange and drop three cells.
  fcells:"l: d9e8 d9ee d9c1 d9e0 d9c9 d9e1 ddd2 ddd9 ddd8 ddd8 dfe0 49 75 @l",
  // FLD / FST(P) retain logical stack order. Include exact signed
  // zeros and a double whose last bits must be rounded on store.
  fstack:"l: d903 d94304 d94308 d9430c d95b10 d95b14 d95b18 d95b1c 49 75 @l",
  fzero:"c70300000080 l: d903 d95314 d95b18 49 75 @l",
  fround:"c7430455555555 c743085555d53f l: dd4304 d95b20 49 75 @l",
  // Round extended pi twice, then exercise every integer store
  // width both with FCW rounding and with truncation.
  fround64:"c7037f030000 d92b l: d9eb dd5310 dd5b18 49 75 @l",
  fist16:"c7030000c03f l: d903 df5310 df5318 df5b20 49 75 @l",
  fist32:"c7030000c0bf l: d903 db5310 db5318 db5b20 49 75 @l",
  fist64:"c7030000c0bf l: d903 df7b10 49 75 @l",
  fisttp:"c703182d4454 c74304fb210940 l: dd03 db4b08 dd03 df4b10 dd03 dd4b18 49 75 @l",
  // Controls for ALU, SSE and branch dispatch.
  flags:"l: 01d0 11c2 39d0 72 @small 31c2 eb @next small: 31d0 next: 49 75 @l",
  pairs:"l: 0f1006 0f104e10 0f57c1 0f1107 83c620 83c710 81fe00086000 72 @next be00006000 bf00086000 next: 49 75 @l",
  jumps:"l: 31d0 40 39c2 73 @low 01c2 eb @done low: 31ca done: f6c107 75 @x 29d0 x: 49 75 @l",
  // Register saves, absolute accumulator operands, segmented SIBs,
  // and a dispatch through a function pointer in writable memory.
  save:"l: 53 56 57 52 50 31d0 5a 58 5f 5e 5b 49 75 @l",
  slots:"l: 89442404 89542408 894c240c 895c2410 8b442404 8b742408 8b7c240c 8b542410 01c2 49 75 @l",
  moffs:"l: a304016000 a108016000 66a310016000 6a00 5e a213016000 02c2 a010016000 49 75 @l",
  segmented:"83e13f l: 3e89448b28 3e03548b28 3689548b28 3633448b28 8d440201 49 83e13f 75 @l eb @l",
  dispatch:"l: c703 &fn 6afd ff7308 ff13 01c2 49 75 @l eb @l fn: 8b442404 0faf442408 c20800",
  jump:"c74304 &outer c703 &inner bf &loop loop: ff23 inner: 40 31c2 ff6304 outer: 49 ffe7",
};

function code(asm) {
  const text=[],labels=new Map(),refs=[];
  for (const word of asm.toLowerCase().trim().split(/\s+/)) {
    if(word.endsWith(":")) labels.set(word.slice(0,-1),text.length);
    else if("@^&".includes(word[0])) {
      const length=word[0]==="@"?1:4;
      refs.push([text.length,word.slice(1),length,word[0]==="&"]);
      text.push(...Array(length).fill(0));
    } else {
      if(!/^(?:[\da-f]{2})+$/.test(word)) throw Error(word);
      text.push(...Buffer.from(word,"hex"));
    }
  }
  const out=Buffer.from(text);
  for (const [at,name,len,absolute] of refs) {
    if(!labels.has(name)) throw Error(name);
    if(absolute) out.writeUInt32LE(Number(start)+labels.get(name),at);
    else out.writeIntLE(labels.get(name)-at-len,at,len);
  }
  return out;
}

function record(module,name,asm,stack=0x700000n,constants) {
  const budget=6144n;
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,shared:true,address:"i64"});
  const space=new PageSpace(module,memory);
  space.map(start,65536n,5);
  space.map(0x600000n,0x15000n,3);
  space.map(stack,0x18000n,3);
  const data=Buffer.from(memory.buffer); code(asm).copy(data,65536);
  if(constants) {
    space.map(0x530000n,0x1a000n,1);
    Buffer.from(constants,"hex").copy(data,0x1a000);
  }
  for(let i=0;i<4096;i++) data[0x15000+i]=(i*71+(i>>4)+0x23)&255;
  const frame=new BigUint64Array(memory.buffer,0,FRAME_BYTES/8);
  frame.set([0x27n,0x10000n,0x5d1n,0x600400n,stack+2048n,stack+2048n,0x600000n,0x600800n]);
  frame[PC]=start;frame[MXCSR]=0x1f80n;frame[FCW]=0x7fn;frame[FSW]=0x20n;frame[FTW]=0xffffn;
  frame[LOCK]=4096n;frame[LOCK_MASK]=255n*64n;
  const res=recordSlice(module,{space,maximum:2n,longMode:false,versionedLocks:true,lock:frame[LOCK],lockMask:frame[LOCK_MASK]},budget);
  if(!res.slice||res.retired!==budget) throw Error(name+" "+String(res.retired)+" "+frame[PC].toString(16));
  // Reproduce the process's private page index only for the two RW
  // mappings we own. Code and data have distinct physical pages.
  for(const row of res.slice.mappings) {
    if(row[0]===start.toString(16)) row[4]=true;
    else if(row[0]==="600000" || row[0]===stack.toString(16)) row[3]=7;
    else if(constants && row[0]==="530000") row[3]=1;
    else throw Error("Unexpected fixture mapping");
  }
  return {version:1,abi:ABI,image:"bench.exe",rva:0,wide:false,stage:name,parts:[res.slice]};
}

export function* pe32Cases(module) {
  for(const [name,asm] of Object.entries(programs)) yield record(module,name,asm);
  // Identical filtered calls with rare, alternating and frequent
  // early returns. The unfiltered arm tests a second stack argument.
  const filter="l: 6a40 51 e8 ^filter 01c2 49 75 @l eb @l filter: 8b442404 ";
  const body=" @zero 8b442408 3b442404 77 @small 33442404 c20800 zero: 31c0 c20800 small: 8b442404 c20800";
  yield record(module,"filterRare",filter+"a81f 74"+body);
  yield record(module,"filterHalf",filter+"a801 74"+body);
  yield record(module,"filterOften",filter+"a81f 75"+body);
  // Sample an image constant page with no entry in the writable index.
  // The two successors vary the register inputs to the next trip.
  const next=" eb @tail tail: 49 f6c101 74 @odd 40 eb @both odd: 42 eb @both both: 31c2 eb @l";
  yield record(module,"palette","l: 83e00f 0fb69000005300 8b049510005300 0103 0303"+next,0x700000n,
    "0008040c020a060e0109050d030b070f"+
    "312213006244230091704e00c4a28100c2e6f30086c6ee003278cc001d379300"+
    "3d5027006174480081ae700099d2a400825ec800a2a3f4008257930069405700");
  // x87 conversion of three channels using one scale and one offset.
  const channel="d80d00005300 d80504005300";
  yield record(module,"calibrate","c70300002041 c7430400002042 c743080000403f l: "+
    "d903 "+channel+" d91f d94304 "+channel+" d95f04 d94308 "+channel+" d95f08"+next,
    0x700000n,"000040bf00008040");
  // One subroutine reads a pointer from the caller's stack, then
  // copies discontiguous fields with MOV, MOVSD and MOVUPS. At +12 the
  // stores change later inputs, so preloading every source is unsafe.
  const copy="893424 l: e8 ^emit 49 75 @l eb @l emit: 8b742404 "+
    "8b4600 894700 f20f104608 f20f114704 0f104610 0f11470c "+
    "8b4630 89471c f20f104638 f20f114720 0f104640 0f114728 c3";
  yield record(module,"project",copy);
  yield record(module,"overprint","8d7e0c "+copy);
  // Turn the page's pseudo-random bytes into finite inputs in [1,2).
  // XMM4/5 hold 0.75 and 1.2, XMM6/7 the fraction mask and exponent.
  const packed="b8ffff7f00 660f6ef0 0fc6f600 b80000803f 660f6ef8 0fc6ff00 "+
    "b80000403f 660f6ee0 0fc6e400 b89a99993f 660f6ee8 0fc6ed00 again: be00006000 ";
  const pair="b940000000 l: 0f1006 0f54c6 0f56c7 0f104e10 0f54ce 0f56cf ";
  const advance=" 0f1107 0f114f10 83c620 83c720 49 75 @l eb @again";
  const mix=pair+"0f59c4 0f58c1 0f5ccd 0f59c8 0f58c5"+advance;
  yield record(module,"blend4",packed+"bf00086000 "+mix);
  // Half a vector of each output becomes input to the next trip.
  yield record(module,"feed4",packed+"bf08006000 "+mix);
  yield record(module,"ratio4",packed+"bf00086000 "+pair+"0f5ec1 0f59c5 0f5cc8"+advance);
  // Reassemble four scalar fields before the packed transform.
  yield record(module,"merge4",packed+"bf00086000 b980000000 l: "+
    "f30f1006 f30f104e04 0f14c1 f30f104e08 f30f10560c 0f14ca 0f16c1 "+
    "0f54c6 0f56c7 0f59c4 0f58c5 0f1107 83c610 83c710 49 75 @l eb @again");
  // Keep the sign and mantissa, set the exponent to make every
  // source finite and nonzero. Compare truncation with nearest-even,
  // four-lane conversion and a write feeding the next iteration.
  const signed="b8ffff7f80 660f6ef0 0fc6f600 b800000043 660f6ef8 0fc6ff00 ";
  const scalar=signed+"b80000903f 660f6ec8 b8000020c1 660f6ed0 again: be00006000 ";
  const read=" l: f30f1006 0f54c6 0f56c7 ";
  const step=" 83c604 83c704 49 75 @l eb @again";
  const array=scalar+"bf00086000 b900020000"+read;
  const trunc="f30f59c1 f30f58c2 f30f2cc0 01c2 0107"+step;
  yield record(module,"toInt",array+trunc);
  yield record(module,"toIntMix",scalar+"bf04006000 b9ff010000"+read+trunc);
  yield record(module,"roundInt",array+"f30f59c1 f30f5cc2 f30f2dc0 31c2 8907"+step);
  yield record(module,"toIntD",array+"f30f5ac0 f20f2cc0 01c2 0107"+step);
  const lanes=signed+"again: be00006000 bf00086000 b980000000 l: 0f1006 0f54c6 0f56c7 ";
  const store=" 0f1107 83c610 83c710 49 75 @l eb @again";
  yield record(module,"toInt4",lanes+"f30f5bc0"+store);
  yield record(module,"roundInt4",lanes+"660f5bc0"+store);
  // All lanes are exactly representable, even with sticky PE clear.
  yield record(module,"toFloat4","b8ffffff00 660f6ef0 0fc6f600 again: be00006000 bf00086000 "+
    "b980000000 l: 0f1006 0f54c6 0f5bc0"+store);
  // Alternate array and frame operands without holding any write
  // stripes, then repeat with independent integer and x87 spills.
  yield record(module,"stackReads","8945fc 8955f8 l: 0306 3345fc 035708 3355f8 01d0 49 75 @l");
  yield record(module,"stackWrites","l: 8945fc 0306 894708 3355fc 8945f8 0317 49 75 @l");
  yield record(module,"stackFReads","c7060000a03f c745f400000040 l: d906 d84df4 d95df8 0345f8 49 75 @l");
  // Pages 0x600 and 0x641 compete for the same tag. Both remain
  // resident in the private index. Alternate loads, stack or frame
  // transfers, then return to the first page.
  yield record(module,"tagcopy","l: 8b06 8b4e04 894500 894d04 8b5500 8b5d04 895608 895e0c 01ca eb @l",0x641000n);
  yield record(module,"tagpush","l: 8b06 8b5604 8b5e08 8b7e0c 50 52 53 57 5a 58 5b 5f 49 75 @l",0x641000n);
}
