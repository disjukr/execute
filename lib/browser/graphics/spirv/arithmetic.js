// SPDX-License-Identifier: MIT
import {addressMath} from "./physical.js";
// Opcodes follow the SPIR-V and GLSL.std.450 grammars. WGSL scalar
// constructors convert a number, bitcast preserves its representation.
const glsl=("_ round round trunc abs abs sign sign floor ceil fract radians degrees sin cos tan asin acos atan "+
  "sinh cosh tanh asinh acosh atanh atan2 pow exp log exp2 log2 sqrt inverseSqrt determinant _ _ _ "+
  "min min min max max max clamp clamp clamp mix _ step smoothstep fma _ _ ldexp "+
  "pack4x8snorm pack4x8unorm pack2x16snorm pack2x16unorm pack2x16float _ unpack2x16snorm unpack2x16unorm "+
  "unpack2x16float unpack4x8snorm unpack4x8unorm _ length distance cross normalize faceForward reflect refract "+
  "firstTrailingBit firstLeadingBit firstLeadingBit _ _ _ min max clamp").split(" ");
const infix={
  128:"+",129:"+",130:"-",131:"-",132:"*",133:"*",134:"/",135:"/",136:"/",137:"%",138:"%",140:"%",
  142:"*",143:"*",144:"*",145:"*",146:"*",164:"==",165:"!=",166:"|",167:"&",170:"==",171:"!=",
  172:">",173:">",174:">=",175:">=",176:"<",177:"<",178:"<=",179:"<=",180:"==",182:"!=",184:"<",
  186:">",188:"<=",190:">=",194:">>",195:">>",196:"<<",197:"|",198:"^",199:"&",
};
const simple={
  84:"transpose",116:"quantizeToF16",148:"dot",154:"any",155:"all",204:"reverseBits",205:"countOneBits",
  207:"dpdx",208:"dpdy",209:"fwidth",210:"dpdxFine",211:"dpdyFine",212:"fwidthFine",
  213:"dpdxCoarse",214:"dpdyCoarse",215:"fwidthCoarse",
};

const call=(name,args)=>name+"("+args.join(", ")+")";

function inverse(s,id,x) {
  const t=s.type(id),n=t.count,name="inverse"+id;
  if (!s.helpers.has(name)) {
    const range=Array.from({length:n},(_,i)=>i);
    // Adjugate, with the column and row removed in transposed order.
    const columns=range.map(i=>call(s.name(t.element),range.map(j=>{
      const items=range.filter(c=>c!==j).flatMap(c=>range.filter(r=>r!==i).map(r=>"a["+c+"]["+r+"]"));
      const minor=n===2 ? items[0] : "determinant("+call("mat"+(n-1)+"x"+(n-1)+"f",items)+")";
      return (i+j)%2 ? "-"+minor : minor;
    })));
    const type=s.name(id);
    s.helpers.set(name,"fn "+name+"(a: "+type+") -> "+type+" { return "+call(type,columns)+" * (1.0 / determinant(a)); }");
  }
  return name+"("+x+")";
}

export function extended(s,inst,ref,store,emit) {
  const {type,id,args:[set,op,...args]}=inst;
  if (s.imports.get(set)!=="GLSL.std.450") throw Error("Unsupported SPIR-V extended instruction set "+s.imports.get(set));
  if (op===34) return inverse(s,type,ref(args[0]));
  if ([35,36,51,52].includes(op)) {
    const name="pair"+id,frac=op<51,second=frac?".whole":".exp";
    emit("let "+name+" = "+(frac?"modf":"frexp")+"("+ref(args[0])+");");
    if (args.length>1) store(args[1],name+second);
    else return call(s.name(type),[name+".fract",name+second]);
    return name+".fract";
  }
  if (!glsl[op] || glsl[op]==="_") throw Error("Unsupported GLSL.std.450 instruction "+op);
  let result=call(glsl[op],args.map(ref));
  if ([73,74,75].includes(op)) result=s.name(type)+"("+result+")";
  return result;
}

function predicate(s,source,x,op) {
  const cast=s.shape(source,"u32");
  const bits="(bitcast<"+cast+">("+x+") & "+cast+"(0x7fffffffu))";
  const limit=cast+"(0x7f800000u)";
  return "("+bits+" "+op+" "+limit+")";
}

export function arithmetic(s,inst,ref) {
  const {op,type,args}=inst;
  const source=s.defs.get(args[0]),dest=s.name(type);
  const a=ref(args[0]),b=args.length>1 ? ref(args[1]) : undefined;
  if (s.type(type).bits===64 || s.type(source).bits===64) {
    const expr=addressMath(s,op,a,b,dest,s.type(source));
    if (expr) return expr;
  }
  if (simple[op]) return call(simple[op],args.map(ref));
  if (infix[op]) {
    const rhs=s.defs.get(args[1]);
    const int=s.component(source).kind==="int" && s.component(rhs).kind==="int";
    const y=op>=194 && op<=196 ? s.shape(type,"u32")+"("+b+")" :
      int && s.name(source)!==s.name(rhs) ? s.name(source)+"("+b+")" : b;
    const value="("+a+" "+infix[op]+" "+y+")";
    return int && s.component(type).kind==="int" && s.name(source)!==dest ? dest+value : value;
  }
  if (op>=109 && op<=115) return dest+"("+a+")";
  if (op>=181 && op<=191 && op%2) {
    const inverse={181:182,183:180,185:190,187:188,189:186,191:184};
    return "!("+a+" "+infix[inverse[op]]+" "+b+")";
  }
  switch(op) {
    case 124: return "bitcast<"+dest+">("+a+")";
    case 126: case 127: return "(-"+a+")";
    case 139: {
      const rem="("+a+" % "+b+")";
      return "select("+rem+", "+rem+" + "+b+", ("+rem+" != "+dest+"()) & (("+rem+" ^ "+b+") < "+dest+"()))";
    }
    case 141: return "("+a+" - "+b+" * floor("+a+" / "+b+"))";
    case 147: return call(dest,Array.from({length:s.type(type).count},(_,i)=>a+" * "+b+"["+i+"]"));
    case 151: case 152: {
      // Full-width product from four 16-bit partial products, also for
      // vectors. Signed multiplication corrects only the upper word.
      const key="multiply"+type,scalar=s.name(source),u=s.shape(source,"u32");
      const sign=op===152 ?
        " - select("+u+"(), y, a < "+scalar+"()) - select("+u+"(), x, b < "+scalar+"())" : "";
      s.helpers.set(key,[
        "fn "+key+"(a: "+scalar+", b: "+scalar+") -> "+dest+" {",
        "let x = "+u+"(a); let y = "+u+"(b);",
        "let mask = "+u+"(65535u); let bits = "+u+"(16u);",
        "let lo = (x & mask) * (y & mask);",
        "let mid = (x >> bits) * (y & mask) + (lo >> bits);",
        "let carry = (x & mask) * (y >> bits) + (mid & mask);",
        "let hi = (x >> bits) * (y >> bits) + (mid >> bits) + (carry >> bits)"+sign+";",
        "return "+dest+"("+scalar+"(x*y), "+scalar+"(hi));",
        "}",
      ].join("\n"));
      return key+"("+a+", "+b+")";
    }
    case 156: return predicate(s,source,a,">");
    case 157: return predicate(s,source,a,"==");
    case 158: return predicate(s,source,a,"<");
    case 168: return "(!"+a+")";
    case 169: return "select("+ref(args[2])+", "+b+", "+a+")";
    case 200: return "(~"+a+")";
    case 201: return "insertBits("+a+", "+b+", u32("+ref(args[2])+"), u32("+ref(args[3])+"))";
    case 202: case 203: return "extractBits("+a+", u32("+b+"), u32("+ref(args[2])+"))";
    default: throw Error("Unsupported SPIR-V opcode "+op+" (result %"+inst.id+")");
  }
}
