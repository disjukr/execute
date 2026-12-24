// SPDX-License-Identifier: MIT
// Controlled variants of the AMD64 PE tests. All programs check their
// own result before the process exit gate returns to the harness.
import assert from "node:assert/strict";
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {runCommand} from "../lib/build-tools.js";

function editFixture(name,from,to) {
  const path=join(import.meta.dirname,"../lib/tests/fixtures/pulmu-"+name+".s");
  const text=readFileSync(path,"utf8");
  assert.equal(text.split(from).length,2,"Unexpected fixture layout in "+path);
  return text.replace(from,to);
}

function loop(setup,body,check,tail="") {
  return `.text
.globl start
.seh_proc start
start:
    .seh_endprologue
    ${setup}
    xorl %eax, %eax
    movl $8000000, %ecx
loop:
    ${body}
    decl %ecx
    jne loop
    ${check}
    jne fail
    movl $42, %eax
    retq
fail:
    movl $1, %eax
    retq
.seh_endproc
${tail}`;
}

// Keep the same two near jumps in both layouts. No stack access, call
// prediction or data page translation is needed in the loop.
function jumps(align) {
  return loop("","jmp add_one\nresume:","cmpl $8000000, %eax",
    `.p2align ${align}
add_one:
    incl %eax
    jmp resume
`);
}

function memory(body,n=4,stored=false) {
  return loop(`leaq 8(%rsp), %rdx
    movl $1, %r8d
    movq %r8, (%rdx)`,Array(n).fill(body).join("\n    "),
    (stored?"movq (%rdx), %rax\n    ":"")+"cmpl $"+(8000000*n)+", %eax");
}

// A bounded binary32 recurrence. Round after each operation. All four
// lanes must match, including the untouched upper lanes of scalar SSE.
function floats(scalar) {
  const suffix=scalar?"ss":"ps";
  let value=0.5;
  const f=Math.fround,constants=[value,0.9,0.1,0.001,1.05].map(f);
  for (let i=0;i<8000000;++i) {
    const v=f(f(f(f(value*constants[1])+constants[2])-constants[3])*constants[4]);
    if (v===value) break;
    value=v;
  }
  const bits=v=>new Uint32Array(Float32Array.of(v).buffer)[0];
  const load=constants.map((c,i)=>`movl $${bits(c)}, %eax
    movd %eax, %xmm${i}
    shufps $0, %xmm${i}, %xmm${i}`).join("\n    ");
  const expected=Array.from({length:4},(_,i)=>bits(scalar && i ? 0.5 : value));
  return loop(load,`mul${suffix} %xmm1, %xmm0
    add${suffix} %xmm2, %xmm0
    sub${suffix} %xmm3, %xmm0
    mul${suffix} %xmm4, %xmm0`,`pcmpeqd expected(%rip), %xmm0
    pmovmskb %xmm0, %eax
    cmpl $65535, %eax`,`.p2align 4
expected:
    .long ${expected.join(", ")}
`);
}

const variants={
  "jump-near":()=>jumps(8),
  "jump-far":()=>jumps(12),
  // Alternate the direction of both zero tests. The second branch also
  // has an independent entry with only the test and jump in its block.
  "test-branch":()=>loop("xorl %edx, %edx",`xorl $1, %edx
    testl %edx, %edx
    je even
    incl %eax
even:
    testq %rdx, %rdx
    jne done
    addl $2, %eax
done:`,"cmpl $12000000, %eax"),
  "call-near":()=>editFixture("cycle",".p2align 12",".p2align 8"),
  "cmp-fit":()=>editFixture("pages",".fill 4088,",".fill 4087,"),
  "cmp-next":()=>editFixture("pages",".fill 4088,",".fill 4096,"),
  "add-reg":()=>memory("addq %r8, %rax"),
  "add-mem":()=>memory("addq (%rdx), %rax"),
  // Alternate between two nodes in Win64 home space. Each pair adds
  // (1 + 0x8101) + (2 + 0x0202) after zero-extending the byte and word.
  "load-linked":()=>loop(`leaq 8(%rsp), %rdx
    leaq 24(%rsp), %r8
    movq %r8, (%rdx)
    movq %rdx, (%r8)
    movq $-32511, 8(%rdx)
    movq $-65022, 8(%r8)
    movabsq $134168000000, %r9`,`movq (%rdx), %rdx
    movzbl 8(%rdx), %r8d
    addq %r8, %rax
    movzwl 8(%rdx), %r8d
    addq %r8, %rax`,"cmpq %r9, %rax"),
  store:()=>memory("addq %r8, %rax\n    movq %rax, (%rdx)",1,true),
  // Integer work separates the three fields in Win64 home space.
  // Each iteration adds 3 + 1 + 5 - 2 + 7 to the accumulator.
  "field-read":()=>loop(`leaq 8(%rsp), %rdx
    movl $3, (%rdx)
    movl $5, 4(%rdx)
    movl $7, 8(%rdx)`,`addl (%rdx), %eax
    incl %eax
    addl 4(%rdx), %eax
    subl $2, %eax
    addl 8(%rdx), %eax`,"cmpl $112000000, %eax"),
  // The three stores read different versions of EAX. Check all three.
  "field-store":()=>loop("leaq 8(%rsp), %rdx",`movl %eax, (%rdx)
    incl %eax
    movl %eax, 4(%rdx)
    incl %eax
    movl %eax, 8(%rdx)`,`cmpl $15999998, (%rdx)
    jne fail
    cmpl $15999999, 4(%rdx)
    jne fail
    cmpl $16000000, 8(%rdx)`),
  // A direct edge separates the store and reload of an invariant record.
  "record-loop":()=>loop(`leaq 8(%rsp), %rdx
    movl $1, (%rdx)
    movl $2, 8(%rdx)`,`addl (%rdx), %eax
    movl %eax, 4(%rdx)
    jmp reload
reload:
    movl 4(%rdx), %eax
    addl 8(%rdx), %eax`,"cmpl $24000000, %eax"),
  // Rotate over eight dwords with a separate block for the index update.
  "scaled-loop":()=>loop(`leaq 8(%rsp), %rdx
    xorl %r8d, %r8d`,`movl %eax, (%rdx,%r8,4)
    jmp reload
reload:
    movl (%rdx,%r8,4), %eax
    incl %eax
    jmp advance
advance:
    incl %r8d
    andl $7, %r8d`,"cmpl $7999999, 28(%rdx)"),
  // Exercise both descending PUSH and ascending Win64 register spills.
  pushes:()=>loop("movl $1, %edx",`pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rsp
    popq %r8
    popq %r9
    popq %rcx
    popq %rax
    addq %r9, %rax`,"cmpl $8000000, %eax"),
  spills:()=>loop("movl $1, %edx",`movq %rax, 8(%rsp)
    movq %rdx, 16(%rsp)
    movq %rcx, 24(%rsp)
    movq %rsp, 32(%rsp)
    movq 8(%rsp), %rax
    addq 16(%rsp), %rax`,"cmpl $8000000, %eax"),
  f32x4:()=>floats(false),
  f32:()=>floats(true),
};

export const controls=[...Object.keys(variants),"cycle","pages"];

// Keep the call count and instruction sequence fixed. Increase the
// number of distinct call targets from a small set on one page to
// thousands across many pages. Each callee checks the selected index
// through Win64 home space and contributes its own immediate to EAX.
export const fanout=[8,64,512,4096].map(n=>{
  const name="fanout-"+n, calls=524288;
  variants[name]=()=>`.text
.globl start
.seh_proc start
start:
    subq $40, %rsp
    .seh_stackalloc 40
    .seh_endprologue
    xorl %eax, %eax
    xorl %r10d, %r10d
    leaq functions(%rip), %r9
    movl $${calls}, %ecx
loop:
    addl $17, %r10d
    andl $${n-1}, %r10d
    movl %r10d, %r11d
    shlq $5, %r11
    addq %r9, %r11
    callq *%r11
    decl %ecx
    jne loop
    cmpl $${calls*(n-1)/2}, %eax
    jne fail
    movl $42, %eax
    addq $40, %rsp
    retq
fail:
    ud2
.seh_endproc
.p2align 12
functions:
    .set id, 0
    .rept ${n}
    .p2align 5, 0xcc
    movl %r10d, 8(%rsp)
    movl $id, %edx
    cmpl %edx, 8(%rsp)
    jne 1f
    addl %edx, %eax
    retq
1:
    ud2
    .set id, id+1
    .endr
`;
  return name;
});

// Consecutive, distinct loops. The initial fallthrough is part of the
// preceding block, so N iterations encounter the back edge N-1 times.
// Force a 32-bit immediate for all addends to keep the stride at 16.
function coldLoops(n) {
  return `.text
.globl start
.seh_proc start
start:
    .seh_endprologue
    xorl %eax, %eax
    .set addend, 1
    .rept 256
    movl $${n}, %ecx
1:
    .byte 0x05
    .long addend
    decl %ecx
    jne 1b
    .byte 0x66, 0x90
    .set addend, addend+1
    .endr
    cmpl $${n*256*257/2}, %eax
    jne fail
    movl $42, %eax
    retq
fail:
    movl $1, %eax
    retq
.seh_endproc
`;
}

export const cold=[32,48,49,50,64,256,512,2048,4096,16384,65536].map(n=>{
  const name="cold-"+n;
  variants[name]=()=>coldLoops(n);
  return name;
});

// Revisit the same working set with a single back edge. Each 16-byte
// block updates memory and contributes its partial sum to EDX. Force
// imm32 even for small addends and jump over a trap between blocks.
export const startup=[1,2,3,4,8,16,64,256,1024].map(n=>{
  const name="startup-"+n;
  const blocks=4096n,passes=BigInt(n);
  const increment=blocks*(blocks+1n)/2n;
  const checksum=increment*(blocks+2n)/3n*passes
    +blocks*increment*passes*(passes-1n)/2n;
  variants[name]=()=>`.text
.globl start
.seh_proc start
start:
    subq $8, %rsp
    .seh_stackalloc 8
    .seh_endprologue
    xorl %edx, %edx
    movl %edx, (%rsp)
    movl $${n}, %ecx
    .p2align 4
again:
    .set addend, 1
    .rept ${blocks}
    movl (%rsp), %eax
    .byte 0x05
    .long addend
    movl %eax, (%rsp)
    addl %eax, %edx
    jmp 1f
    int3
1:
    .set addend, addend+1
    .endr
    decl %ecx
    jne again
    cmpl $${BigInt.asIntN(32,increment*passes)}, (%rsp)
    jne fail
    cmpl $${BigInt.asIntN(32,checksum)}, %edx
    jne fail
    movl $42, %eax
    jmp done
fail:
    movl $1, %eax
done:
    addq $8, %rsp
    retq
.seh_endproc
`;
  return name;
});

export const scene=["scene-linear","scene-tree","scene-dispatch"];

// The guest traverses the same hierarchy in each case. Independently
// round every product and sum, then check all four lanes on every frame.
function sceneDefines(mode) {
  const count=2048,frames=512;
  const periods=[8,17,29,37];
  const pos=new Float32Array(count*4),bits=new Uint32Array(pos.buffer);
  const scale=Float32Array.of(0.95,1,1.1,0.875);
  let expected=0;
  for(let tick=1;tick<=frames;++tick) {
    for(let lane=0;lane<4;++lane) pos[lane]=tick+lane;
    for(let i=1;i<count;++i) {
      const k=(i^(i>>4)^(i>>8))&3;
      for(let lane=0;lane<4;++lane) {
        const at=i*4+lane;
        pos[at]=i%periods[lane]+Math.fround(pos[(i>>1)*4+lane]*scale[k]);
        expected=(expected+bits[at])>>>0;
      }
    }
  }
  return ["-DMODE="+mode,"-DCOUNT="+count,"-DFRAMES="+frames,"-DEXPECTED="+expected+"u"];
}

// Hold call count and the working data set fixed while increasing the
// number of distinct functions. Their instruction streams, conditional
// writes and layouts vary. The mixed case has a long cold tail.
export const handlers=["handlers-16","handlers-256","handlers-2048","handlers-mixed"];

function handlerProgram(name) {
  const mixed=name==="handlers-mixed",count=mixed ? 2048 : Number(name.split("-")[1]);
  const calls=524288;
  // The odd stride visits every target in a power-of-two table.
  // In the mixed workload visit the full table every sixteenth call
  // and the first 256 targets on one quarter of the calls.
  function target(i) {
    if (!mixed) return i*157 & (count-1);
    if (!(i&15)) return (i>>4)*157 & 2047;
    if ((i&3)===1) return (i>>2)*157 & 255;
    return i&15;
  }
  const a=new Uint32Array(128),b=new Uint32Array(128),c=new Uint32Array(128);
  let expected=0;
  for (let i=0;i<calls;++i) {
    const j=(i>>5)&127;
    const k=target(i);
    const x=a[j],y=b[j],z=c[j];
    let v;
    switch (k&3) {
      case 0: v=x+y+i; break;
      case 1: v=(x^z)-i; break;
      case 2: v=Math.imul(y,3)+i-z; break;
      case 3: v=(y+i)^(x>>>3); break;
    }
    a[j]=v+k+1;
    if (a[j]&(1<<((k>>2)&15))) c[j]=x+i;
    b[j]=a[j]+(y>>>1);
    expected=(expected+(b[j]^c[j]))>>>0;
  }
  const list=Array.from({length:count},(_,k)=>"update"+k);
  const code=list.map((fn,k)=>{
    const expr=["x+y+i","(x^s->c)-i","y*3+i-s->c","(y+i)^(x>>3)"][k&3];
    return `static unsigned ${fn}(State *s, unsigned i) {
    unsigned x=s->a, y=s->b;
    s->a=(${expr})+${k+1}u;
    if (s->a & ${1<<((k>>2)&15)}u) s->c=x+i;
    s->b=s->a+(y>>1);
    return s->b ^ s->c;
}`;
  });
  return `typedef struct { unsigned a,b,c; } State;
static State state[128];
${code.join("\n")}
static unsigned (*const table[])(State *,unsigned)={${list.join(",")}};
int start(void) {
    unsigned sum=0;
    for (unsigned i=0;i<${calls};++i) {
        unsigned k=${mixed ? "!(i&15) ? (i>>4)*157&2047 : (i&3)==1 ? (i>>2)*157&255 : i&15" : "i*157&"+(count-1)};
        sum+=table[k](&state[i>>5&127],i);
    }
    return sum==${expected}u ? 42 : 1;
}\n`;
}

// Build before warming either engine. Keep the runtime and PE fixtures
// untouched, including their timestamps and unwind directories.
export function buildControls(names) {
  const dir=join(import.meta.dirname,"../build/tier1-controls");
  const files=new Map();
  for (const name of names) {
    const mode=scene.indexOf(name);
    if (mode<0 && !Object.hasOwn(variants,name) && !handlers.includes(name)) continue;
    mkdirSync(dir,{recursive:true});
    const args=["zig","cc","-target","x86_64-windows-msvc","-c"];
    if (mode>=0) {
      args.push("-O2","-ffp-contract=off","-ffreestanding",...sceneDefines(mode),
        join(import.meta.dirname,"tier1-scene.c"));
    } else if (handlers.includes(name)) {
      writeFileSync(join(dir,name+".c"),handlerProgram(name));
      args.push("-O2","-ffreestanding",name+".c");
    } else {
      writeFileSync(join(dir,name+".s"),variants[name]());
      args.push(name+".s");
    }
    runCommand([...args,"-o",name+".obj"],dir);
    runCommand(["zig","lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+name+".exe",name+".obj"],dir);
    files.set(name,readFileSync(join(dir,name+".exe")));
  }
  return files;
}
