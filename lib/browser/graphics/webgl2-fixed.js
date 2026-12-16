import {GraphicsError,dxtFamily,fixedMipLayout} from "./contract.js";

// D3D9 fixed functions in GLSL ES 3.0. Guest matrices are row-major.
// Uploading them as columns for the reversed multiplication order also
// preserves the Direct3D texture-coordinate transforms.
const vs=`#version 300 es
layout(location=0) in vec4 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec4 diffuse;
layout(location=3) in vec4 specular;
layout(location=4) in vec2 coord0;
layout(location=5) in vec2 coord1;
layout(location=6) in vec2 coord2;
layout(location=7) in vec2 coord3;
uniform mat4 world, view, projection, texMatrix[4];
uniform vec4 viewport;
uniform ivec4 coordSource, coordTransform;
uniform bool screenSpace, lighting, unitNormals, addSpecular;
uniform vec4 material[4], ambient;
uniform float power;
uniform ivec4 materialSource;
uniform int numLights;
// Type, position; range, direction; attenuation, falloff; cone; three colors.
uniform vec4 lights[56];
out vec4 primary, secondary;
out vec2 uv[4];

vec4 source(int k, vec4 fallback) {
  return k==1 ? diffuse.bgra : k==2 ? specular.bgra : fallback;
}
vec3 unit(vec3 v) {
  float d=dot(v,v);
  return d>0.0 ? v*inversesqrt(d) : vec3(0);
}
void main() {
  mat4 modelView=view*world;
  vec4 eye=modelView*vec4(position.xyz,1);
  if(screenSpace) {
    vec2 ndc=2.0*(position.xy+0.5-viewport.xy)/viewport.zw-1.0;
    gl_Position=vec4(ndc,2.0*position.z-1.0,1.0)/(position.w!=0.0 ? position.w : 1.0);
  } else {
    vec4 p=projection*eye;
    gl_Position=vec4(vec2(p.x,-p.y)+p.w/viewport.zw,2.0*p.z-p.w,p.w);
  }
  gl_PointSize=1.0;
  primary=diffuse.bgra;
  secondary=specular.bgra;
  vec3 n=vec3(0);
  if(lighting || any(greaterThanEqual(coordSource,ivec4(65536)))) {
    mat3 linear=mat3(modelView);
    if(abs(determinant(linear))>1e-20) n=transpose(inverse(linear))*normal;
    if(unitNormals) n=unit(n);
  }
  if(lighting) {
    vec4 kd=source(materialSource.x,material[0]),ka=source(materialSource.y,material[1]);
    vec4 ks=source(materialSource.z,material[2]),ke=source(materialSource.w,material[3]);
    vec3 color=ke.rgb+ambient.rgb*ka.rgb,shine=vec3(0);
    for(int j=0;j<numLights;++j) {
      int i=j*7;
      vec4 point=lights[i],direction=lights[i+1],att=lights[i+2],cone=lights[i+3];
      vec3 dir=unit(mat3(view)*direction.yzw);
      vec3 l=-dir;
      float scale=1.0;
      if(point.x<3.0) {
        vec3 delta=(view*vec4(point.yzw,1)).xyz-eye.xyz;
        float d=length(delta);
        if(d>direction.x) continue;
        l=unit(delta);
        scale=1.0/max(dot(att.xyz,vec3(1,d,d*d)),1e-20);
        if(point.x==2.0) {
          float theta=dot(-l,dir);
          if(theta<=cone.y) continue;
          if(theta<cone.x) scale*=pow((theta-cone.y)/(cone.x-cone.y),att.w);
        }
      }
      float incidence=max(0.0,dot(n,l));
      color+=scale*(ka.rgb*lights[i+6].rgb+kd.rgb*lights[i+4].rgb*incidence);
      if(addSpecular && incidence>0.0) {
        vec3 h=unit(l-unit(eye.xyz));
        shine+=ks.rgb*lights[i+5].rgb*scale*pow(max(dot(n,h),0.0),power);
      }
    }
    primary=clamp(vec4(color,kd.a),0.0,1.0);
    secondary=clamp(vec4(shine,0),0.0,1.0);
  }
  vec2 coords[4]=vec2[4](coord0,coord1,coord2,coord3);
  for(int i=0;i<4;++i) {
    int sourceIndex=coordSource[i]&65535,generated=coordSource[i]>>16;
    vec4 tc=vec4(coords[min(sourceIndex,3)],1,0);
    if(generated==1) tc=vec4(n,1);
    else if(generated==2) tc=eye;
    else if(generated==3) tc=vec4(reflect(unit(eye.xyz),n),1);
    if(coordTransform[i]!=0) {
      tc=texMatrix[i]*tc;
      if((coordTransform[i]&256)!=0) {
        float divisor=tc[clamp((coordTransform[i]&255)-1,0,3)];
        if(divisor!=0.0) tc.xy/=divisor;
      }
    }
    uv[i]=tc.xy;
  }
}`;

const fs=`#version 300 es
precision highp float;
precision highp int;
in vec4 primary,secondary;
in vec2 uv[4];
uniform sampler2D images[4];
uniform vec4 factor,constantColor[4];
uniform ivec4 rgbOp[4],alphaOp[4];
uniform ivec4 resultArg;
uniform bool addSpecular;
uniform int alphaFunc,alphaRef;
out vec4 color;

vec4 arg(int n,vec4 current,vec4 tmp,vec4 sampled,vec4 k) {
  int selector=n&15;
  vec4 v=selector==0 ? primary : selector==1 ? current : selector==2 ? sampled :
    selector==3 ? factor : selector==4 ? secondary : selector==5 ? tmp : k;
  if((n&32)!=0) v=v.aaaa;
  if((n&16)!=0) v=1.0-v;
  return v;
}
vec4 combine(ivec4 code,vec4 current,vec4 tmp,vec4 tex,vec4 k) {
  vec4 a=arg(code.y,current,tmp,tex,k),b=arg(code.z,current,tmp,tex,k);
  switch(code.x) {
    case 2: return a;
    case 3: return b;
    case 4: return a*b;
    case 5: return 2.0*a*b;
    case 6: return 4.0*a*b;
    case 7: return a+b;
    case 8: return a+b-0.5;
    case 9: return 2.0*(a+b-0.5);
    case 10: return a-b;
    case 11: return a+b-a*b;
    case 12: return mix(b,a,primary.a);
    case 13: return mix(b,a,tex.a);
    case 14: return mix(b,a,factor.a);
    case 15: return a+b*(1.0-tex.a);
    case 16: return mix(b,a,current.a);
    case 18: return a+b*a.a;
    case 19: return a*b+a.a;
    case 20: return a+(1.0-a.a)*b;
    case 21: return (1.0-a)*b+a.a;
    case 24: return vec4(dot(2.0*a.rgb-1.0,2.0*b.rgb-1.0));
    case 25: return a*b+arg(code.w,current,tmp,tex,k);
    case 26: return mix(b,a,arg(code.w,current,tmp,tex,k));
  }
  return current;
}
bool compare(int v) {
  return alphaFunc==0 || alphaFunc==8 || (alphaFunc==2 && v<alphaRef) ||
    (alphaFunc==3 && v==alphaRef) || (alphaFunc==4 && v<=alphaRef) ||
    (alphaFunc==5 && v>alphaRef) || (alphaFunc==6 && v!=alphaRef) ||
    (alphaFunc==7 && v>=alphaRef);
}
void applyStage(int i,vec4 tex,inout vec4 cur,inout vec4 tmp) {
  vec4 value=combine(rgbOp[i],cur,tmp,tex,constantColor[i]);
  if(rgbOp[i].x!=24) value.a=combine(alphaOp[i],cur,tmp,tex,constantColor[i]).a;
  value=clamp(value,0.0,1.0);
  if(resultArg[i]==5) tmp=value; else cur=value;
}
void main() {
  vec4 cur=primary,tmp=vec4(0);
  // Keep implicit derivatives out of loops with a break. On ANGLE/D3D
  // those texture reads can silently sample level zero at any distance.
  // The CPU already disables every stage after the first disabled one.
  if(rgbOp[0].x>=2) applyStage(0,texture(images[0],uv[0]),cur,tmp);
  if(rgbOp[1].x>=2) applyStage(1,texture(images[1],uv[1]),cur,tmp);
  if(rgbOp[2].x>=2) applyStage(2,texture(images[2],uv[2]),cur,tmp);
  if(rgbOp[3].x>=2) applyStage(3,texture(images[3],uv[3]),cur,tmp);
  if(!compare(int(cur.a*255.0+0.5))) discard;
  color=cur;
  if(addSpecular) color.rgb+=secondary.rgb;
}`;

const invalid=message=>new GraphicsError("invalid-input",message);
const failure=message=>new GraphicsError("backend-failure",message);

function createProgram(gl) {
  const program=gl.createProgram();
  if (!program) throw failure("Cannot allocate fixed-function program");
  try {
    for (const [type,source] of [[gl.VERTEX_SHADER,vs],[gl.FRAGMENT_SHADER,fs]]) {
      const shader=gl.createShader(type);
      if (!shader) throw failure("Cannot allocate fixed-function shader");
      try {
        gl.shaderSource(shader,source);
        gl.compileShader(shader);
        if (!gl.getShaderParameter(shader,gl.COMPILE_STATUS)) throw failure(gl.getShaderInfoLog(shader));
        gl.attachShader(program,shader);
      } finally { gl.deleteShader(shader); }
    }
    gl.linkProgram(program);
    if (!gl.getProgramParameter(program,gl.LINK_STATUS)) throw failure(gl.getProgramInfoLog(program));
    const uniforms={};
    for (const name of ["world","view","projection","texMatrix","viewport","coordSource","coordTransform",
        "screenSpace","lighting","unitNormals","addSpecular","material","ambient","power","materialSource",
        "numLights","lights","images","factor","constantColor","rgbOp","alphaOp","resultArg","alphaFunc","alphaRef"])
      uniforms[name]=gl.getUniformLocation(program,name);
    return {program,uniforms};
  } catch (error) {
    gl.deleteProgram(program);
    throw error;
  }
}

// A D3D9 system-memory level has DWORD-aligned rows. Decode only at
// publication, so subsequent draws reference the resident WebGL image.
// The FourCC is also the D3D9 format value. DXT2 and DXT4 carry
// premultiplied colour in the same blocks as DXT3 and DXT5 respectively.
export function fixedLevels(kind,width,height,bytes) {
  const layout=fixedMipLayout(kind,width,height,bytes.length);
  if (!layout) throw invalid("Invalid D3D9 mip chain");
  return layout.map(({width,height,offset,size})=>({width,height,bytes:bytes.subarray(offset,offset+size)}));
}

export function nativeDxt(dxt,dims) {
  // S3TC requires a block-aligned base and block-aligned mips until
  // a dimension reaches 2 or 1. Use Wine for other legal D3D9 extents.
  const w=dims&65535,h=dims>>>16;
  return !!dxt.extension && w>=4 && h>=4 && !(w&(w-1)) && !(h&(h-1));
}

// The decompressor is loaded only if a compressed texture reaches a device
// without native support. The returned view is valid until the next level.
export function wineDxtDecoder(instance) {
  const {memory,decode,__heap_base}=instance.exports;
  const input=__heap_base.value;
  return (bc,{width,height,bytes})=>{
    const output=input+bytes.length;
    const size=width*height*4;
    const extra=output+size-memory.buffer.byteLength;
    if (extra>0) memory.grow(Math.ceil(extra/65536));
    new Uint8Array(memory.buffer,input,bytes.length).set(bytes);
    decode(input,output,width,height,bc);
    return new Uint8Array(memory.buffer,output,size);
  };
}

function uploadTexture(gl,dxt,kind,levels,native) {
  const bc=dxtFamily(kind);
  const ext=dxt.extension;
  const format=native && [0,ext.COMPRESSED_RGBA_S3TC_DXT1_EXT,ext.COMPRESSED_RGBA_S3TC_DXT3_EXT,
    ext.COMPRESSED_RGBA_S3TC_DXT5_EXT][bc];
  gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAX_LEVEL,levels.length-1);
  for (let i=0;i<levels.length;i++) {
    const mip=levels[i];
    if (native) gl.compressedTexImage2D(gl.TEXTURE_2D,i,format,mip.width,mip.height,0,mip.bytes);
    else gl.texImage2D(gl.TEXTURE_2D,i,gl.RGBA8,mip.width,mip.height,0,gl.RGBA,gl.UNSIGNED_BYTE,
      bc ? dxt.decode(bc,mip) : fixedPixels(kind,mip.width,mip.height,mip.bytes));
  }
}

const littleEndian=new Uint8Array(Uint32Array.of(1).buffer)[0]===1;
export function fixedPixels(format,width,height,bytes) {
  const bpp=format===21 || format===22 ? 4 : [23,25,26].includes(format) ? 2 :
    format===28 || format===50 ? 1 : 0;
  const pitch=(width*bpp+3)&~3;
  if (!bpp || !Number.isInteger(width) || !Number.isInteger(height) || width<1 || width>4096 ||
      height<1 || height>4096 || bytes.length!==pitch*height) throw invalid("Invalid fixed texture extent");
  const out=new Uint8Array(width*height*4);
  if (bpp===4 && littleEndian && !(bytes.byteOffset&3)) {
    // Swap red and blue one texel at a time, leaving the upload intact.
    const src=new Uint32Array(bytes.buffer,bytes.byteOffset,width*height),dst=new Uint32Array(out.buffer);
    const alpha=format===22 ? 0xff000000 : 0;
    for (let i=0;i<src.length;i++) {
      const c=src[i];
      dst[i]=(c&0xff00ff00)|((c&255)<<16)|((c>>>16)&255)|alpha;
    }
    return out;
  }
  for (let y=0,j=0;y<height;y++) {
    for (let x=0,i=y*pitch;x<width;x++,i+=bpp,j+=4) {
      if (bpp===4) {
        out[j]=bytes[i+2]; out[j+1]=bytes[i+1]; out[j+2]=bytes[i]; out[j+3]=format===21 ? bytes[i+3] : 255;
      } else if (bpp===1) {
        out[j]=out[j+1]=out[j+2]=format===50 ? bytes[i] : 255;
        out[j+3]=format===28 ? bytes[i] : 255;
      } else {
        const word=bytes[i]|(bytes[i+1]<<8);
        if (format===26) {
          out[j]=(word>>8&15)*17; out[j+1]=(word>>4&15)*17; out[j+2]=(word&15)*17; out[j+3]=(word>>12)*17;
        } else {
          const six=format===23,r=word>>(six ? 11 : 10)&31,g=word>>5&(six ? 63 : 31),b=word&31;
          out[j]=r<<3|r>>2; out[j+1]=six ? g<<2|g>>4 : g<<3|g>>2; out[j+2]=b<<3|b>>2;
          out[j+3]=six || word&0x8000 ? 255 : 0;
        }
      }
    }
  }
  return out;
}

export function fixedGeometry(words,vertexBytes,indices,objects) {
  const [,,fvf,stride,offset,kind,first,elements,min,count]=words;
  const pos=fvf&14,texCount=fvf>>8&15;
  if ((fvf&0xffff&~0xff6) || (pos!==2 && pos!==4) || (pos===4 && (fvf&16)) || texCount>4 || (fvf>>>(16+2*texCount)))
    throw invalid("Invalid fixed vertex format");
  const coords=[];
  let size=(pos===2 ? 12 : 16)+(fvf&16 ? 12 : 0)+(fvf&32 ? 4 : 0)+(fvf&64 ? 4 : 0)+(fvf&128 ? 4 : 0);
  for (let i=0;i<texCount;i++) {
    const components=((1+(fvf>>>(16+2*i)))&3)+1;
    coords.push(components);
    size+=4*components;
  }
  // An explicit declaration supplies a buffer, start and stride for every
  // active input. Never apply a combined FVF stride to independent streams.
  let attributes;
  if (words.length===476) {
    if (words[452]!==words[0] || stride || offset || (fvf&32))
      throw invalid("Invalid fixed declaration");
    attributes=[];
    const sizes=[pos===2 ? 12 : 16,fvf&16 ? 12 : 0,fvf&64 ? 4 : 0,fvf&128 ? 4 : 0,...coords.map(c=>4*c)];
    for (let i=0;i<8;i++) {
      const start=452+i*3;
      const name=words[start],at=words[start+1],step=words[start+2];
      if (!sizes[i]) {
        if (name || at || step) throw invalid("Unexpected fixed attribute");
        continue;
      }
      const vb=objects?.get(name);
      if (vb?.kind!==1 || step<sizes[i] || step>256 || (at|step)&3 ||
          at+(min+count-1)*step+sizes[i]>vb.size)
        throw invalid("Invalid fixed attribute range");
      attributes[i]={buffer:vb.buffer,offset:at,stride:step};
    }
  } else if (stride<size || stride>256 || (offset|stride)&3 || offset+(min+count-1)*stride+size>vertexBytes)
    throw invalid("Invalid fixed vertex range");
  if (!count ||
      !elements || elements>3145728 || kind<1 || kind>6 || (kind===2 && elements%2) ||
      (kind===3 && elements<2) || (kind===4 && elements%3) || (kind>=5 && elements<3))
    throw invalid("Invalid fixed draw range");
  if (indices) {
    if (first+elements>indices.length) throw invalid("Invalid fixed index range");
    const restart=indices.BYTES_PER_ELEMENT===2 ? 65535 : 0xffffffff;
    for (let i=first;i<first+elements;i++) {
      const index=indices[i];
      if (index<min || index-min>=count || index===restart) throw invalid("Invalid fixed vertex index");
    }
  } else if (first!==min || elements!==count) throw invalid("Invalid fixed vertex range");
  return {fvf,stride,offset,kind,first,elements,coords,attributes};
}

function color(c,result,i) {
  result[i]=(c>>>16&255)/255;
  result[i+1]=(c>>>8&255)/255;
  result[i+2]=(c&255)/255;
  result[i+3]=(c>>>24)/255;
}

export function anisotropySupport(gl) {
  const extension=gl.getExtension?.("EXT_texture_filter_anisotropic");
  const limit=extension && gl.getParameter(extension.MAX_TEXTURE_MAX_ANISOTROPY_EXT);
  return {extension,max:limit>=2 ? Math.min(16,Math.floor(limit)) : 1};
}

export function createFixedPipeline(gl,checkError,dxt={extension:gl.getExtension?.("WEBGL_compressed_texture_s3tc")}) {
  const anisotropy=anisotropySupport(gl);
  let state,activeTarget,activeDepth,allocated=0;
  const objects=new Map(),samplers=new Map();
  const modes=[0,gl.POINTS,gl.LINES,gl.LINE_STRIP,gl.TRIANGLES,gl.TRIANGLE_STRIP,gl.TRIANGLE_FAN];
  const depthFuncs=[0,gl.NEVER,gl.LESS,gl.EQUAL,gl.LEQUAL,gl.GREATER,gl.NOTEQUAL,gl.GEQUAL,gl.ALWAYS];
  const vao=gl.createVertexArray(),white=gl.createTexture();
  if (!vao || !white) throw failure("Cannot allocate D3D9 pipeline state");
  gl.bindTexture(gl.TEXTURE_2D,white);
  gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA8,1,1,0,gl.RGBA,gl.UNSIGNED_BYTE,new Uint8Array([255,255,255,255]));
  gl.bindTexture(gl.TEXTURE_2D,null);

  function destroy(obj) {
    if (obj.buffer) gl.deleteBuffer(obj.buffer);
    if (obj.depth) gl.deleteRenderbuffer(obj.depth);
    if (obj.image) gl.deleteTexture(obj.image);
  }
  function release(name) {
    const previous=objects.get(name);
    if (previous) {
      if (previous===activeTarget || previous===activeDepth) throw invalid("Cannot retire a bound D3D9 attachment");
      objects.delete(name);
      allocated-=previous.size;
      destroy(previous);
    }
  }
  function upload(name,kind,dims,bytes) {
    const width=dims&0xffff,height=dims>>>16;
    const previous=objects.get(name);
    const bc=dxtFamily(kind);
    const levels=kind>3 ? fixedLevels(kind,width,height,bytes) : undefined;
    const native=bc && nativeDxt(dxt,dims);
    const size=levels ? native ? bytes.length : levels.reduce((n,m)=>n+m.width*m.height*4,0) :
      bytes.byteLength;
    if (previous && (previous.kind!==kind || previous.renderable)) throw invalid("Resource kind mismatch");
    if (allocated-(previous?.size??0)+size>536870912 || (!previous && objects.size>=8192))
      throw invalid("D3D9 fixed resource budget exceeded");
    const obj={kind,size,width,height};
    try {
      if (kind<=3) {
        const unit=kind===2 ? 2 : 4;
        if ((dims!==0 && dims!==0x200) || bytes.length%unit) throw invalid("Invalid buffer usage or alignment");
        if (kind>1) {
          const ArrayType=kind===2 ? Uint16Array : Uint32Array;
          obj.indices=new ArrayType(bytes.buffer,bytes.byteOffset,bytes.byteLength/unit).slice();
        }
        obj.buffer=gl.createBuffer();
        if (!obj.buffer) throw failure("Cannot allocate buffer");
        const target=kind===1 ? gl.ARRAY_BUFFER : gl.ELEMENT_ARRAY_BUFFER;
        gl.bindBuffer(target,obj.buffer);
        // D3DUSAGE_DYNAMIC describes buffers that can be updated between
        // draws. Let the driver choose storage suitable for streaming.
        try { gl.bufferData(target,bytes,dims===0x200 ? gl.DYNAMIC_DRAW : gl.STATIC_DRAW); }
        finally { gl.bindBuffer(target,null); }
      } else {
        if (bc && !native && !dxt.decode) throw new GraphicsError("unsupported","No DXT decoder");
        obj.image=gl.createTexture();
        if (!obj.image) throw failure("Cannot allocate texture");
        gl.bindTexture(gl.TEXTURE_2D,obj.image);
        try {
          uploadTexture(gl,dxt,kind,levels,native);
        } finally { gl.bindTexture(gl.TEXTURE_2D,null); }
      }
      checkError("D3D9 resource upload");
    } catch (error) { destroy(obj); throw error; }
    release(name);
    objects.set(name,obj);
    allocated+=size;
  }
  function update(name,kind,offset,bytes) {
    const obj=objects.get(name);
    if (!obj?.buffer || obj.kind!==kind || offset>obj.size-bytes.length)
      throw invalid("Invalid D3D9 buffer range");
    // Preserve both attribute bindings and the current VAO's element
    // buffer when an application streams geometry between draws.
    const target=gl.COPY_WRITE_BUFFER;
    gl.bindBuffer(target,obj.buffer);
    try { gl.bufferSubData(target,offset,bytes); }
    finally { gl.bindBuffer(target,null); }
    checkError("D3D9 buffer update");
    if (obj.indices) new Uint8Array(obj.indices.buffer).set(bytes,offset);
  }
  function depthTarget(name,dims) {
    if (!name) return activeDepth=undefined;
    const width=dims&0xffff,height=dims>>>16;
    let next=objects.get(name);
    if (next && (next.kind!==75 || next.width!==width || next.height!==height))
      throw invalid("Mismatched D3D9 depth surface");
    if (!next) {
      const size=width*height*4;
      if (allocated+size>536870912 || objects.size>=8192) throw invalid("D3D9 depth budget exceeded");
      objects.set(name,next={kind:75,width,height,size});
      allocated+=size;
    }
    return activeDepth=next;
  }
  function target(name,kind,dims) {
    if (!name) return activeTarget=undefined;
    const width=dims&0xffff,height=dims>>>16;
    let next=objects.get(name);
    if (next && (next.kind!==kind || next.width!==width || next.height!==height))
      throw invalid("Mismatched render target");
    if (!next) {
      const size=width*height*4;
      if (allocated+size>536870912 || objects.size>=8192) throw invalid("D3D9 render texture budget exceeded");
      const image=gl.createTexture();
      if (!image) throw failure("Cannot allocate D3D9 render texture");
      gl.bindTexture(gl.TEXTURE_2D,image);
      try {
        gl.texStorage2D(gl.TEXTURE_2D,1,gl.RGBA8,width,height);
        checkError("D3D9 render texture allocation");
      } catch (error) {
        gl.deleteTexture(image);
        throw error;
      } finally { gl.bindTexture(gl.TEXTURE_2D,null); }
      next={image,kind,width,height,size};
      objects.set(name,next);
      allocated+=size;
    }
    next.renderable=true;
    next.alpha=kind===21;
    return activeTarget=next;
  }
  function sampler(u,v,mag,min,mip,requested=1) {
    if (u<1 || u>3 || v<1 || v>3 || mag<1 || mag>3 || min<1 || min>3 || mip>2)
      throw invalid("Unsupported sampler state");
    const degree=mag===3 || min===3 ? Math.max(1,Math.min(requested,anisotropy.max)) : 1;
    const key=u|(v<<2)|(mag<<4)|(min<<6)|(mip<<8)|(degree<<10);
    let s=samplers.get(key);
    if (!s) {
      s=gl.createSampler();
      if (!s) throw failure("Cannot allocate sampler");
      const modes=[0,gl.REPEAT,gl.MIRRORED_REPEAT,gl.CLAMP_TO_EDGE];
      const filters=min===1 ? [gl.NEAREST,gl.NEAREST_MIPMAP_NEAREST,gl.NEAREST_MIPMAP_LINEAR] :
        [gl.LINEAR,gl.LINEAR_MIPMAP_NEAREST,gl.LINEAR_MIPMAP_LINEAR];
      gl.samplerParameteri(s,gl.TEXTURE_WRAP_S,modes[u]);
      gl.samplerParameteri(s,gl.TEXTURE_WRAP_T,modes[v]);
      gl.samplerParameteri(s,gl.TEXTURE_MAG_FILTER,mag===1 ? gl.NEAREST : gl.LINEAR);
      gl.samplerParameteri(s,gl.TEXTURE_MIN_FILTER,filters[mip]);
      if (degree>1) gl.samplerParameterf(s,anisotropy.extension.TEXTURE_MAX_ANISOTROPY_EXT,degree);
      samplers.set(key,s);
    }
    return s;
  }

  const lights=new Float32Array(56*4),colors=new Float32Array(4);
  const constantColor=new Float32Array(16);
  const rgb=new Int32Array(16),alpha=new Int32Array(16),results=new Int32Array(4);
  const sources=new Int32Array(4),transforms=new Int32Array(4),matrices=new Float32Array(64);
  const units=new Int32Array([0,1,2,3]);

  // Only retain bindings while the renderer owns an uninterrupted group of
  // draws. Compare a private copy of the original words, including float bits.
  const last=new Uint32Array(476);
  const images=new Array(4),filters=new Array(4);
  let bound=false,lastLength=0;
  function same(w,from,end) {
    if (!lastLength) return false;
    for (let i=from;i<end;++i) if (w[i]!==last[i]) return false;
    return true;
  }
  function setUniforms(u,w,f,viewport) {
    if (!lastLength) {
      gl.uniform4f(u.viewport,...viewport);
      gl.uniform1iv(u.images,units);
    }
    if (!same(w,32,48)) gl.uniformMatrix4fv(u.world,false,f,32,16);
    if (!same(w,48,64)) gl.uniformMatrix4fv(u.view,false,f,48,16);
    if (!same(w,64,80)) gl.uniformMatrix4fv(u.projection,false,f,64,16);
    if (!same(w,13,26) || ((w[2]^last[2])&0xc4) || !same(w,80,97) || !same(w,100,100+26*w[25])) {
      gl.uniform1i(u.screenSpace,!!(w[2]&4));
      gl.uniform1i(u.lighting,!!w[13]);
      gl.uniform1i(u.unitNormals,!!w[14]);
      gl.uniform1i(u.addSpecular,!!w[20]);
      gl.uniform4fv(u.material,f,80,16);
      gl.uniform1f(u.power,f[96]);
      const src=i=>w[15] && ((w[i]===1 && (w[2]&64)) || (w[i]===2 && (w[2]&128))) ? w[i] : 0;
      gl.uniform4i(u.materialSource,src(16),src(17),src(18),src(19));
      color(w[21],colors,0);
      gl.uniform4fv(u.ambient,colors,0,4);
      color(w[22],colors,0);
      gl.uniform4fv(u.factor,colors,0,4);
      gl.uniform1i(u.alphaFunc,w[23]);
      gl.uniform1i(u.alphaRef,w[24]);
      gl.uniform1i(u.numLights,w[25]);
      for (let i=0;i<w[25];i++) {
        const a=100+26*i,b=28*i;
        lights[b]=w[a];
        lights.set(f.subarray(a+13,a+16),b+1);
        lights[b+4]=f[a+19];
        lights.set(f.subarray(a+16,a+19),b+5);
        lights.set(f.subarray(a+21,a+24),b+8);
        lights[b+11]=f[a+20];
        lights[b+12]=Math.cos(f[a+24]/2);
        lights[b+13]=Math.cos(f[a+25]/2);
        lights.set(f.subarray(a+1,a+13),b+16);
      }
      if (w[25]) gl.uniform4fv(u.lights,lights,0,w[25]*28);
    }

    let active=true,changed=false;
    for (let i=0;i<4;i++) {
      const a=308+36*i,b=4*i;
      const image=w[a] ? objects.get(w[a])?.image : null;
      if (w[a] && (!image || image===activeTarget?.image)) throw invalid("Missing or active D3D9 texture");
      // A missing texture disables the first stage whose COLORARG1 selects it.
      active=active && w[a+7]>1 && (image || (w[a+8]&15)!==2);
      const s=active ? sampler(w[a+1],w[a+2],w[a+3],w[a+4],w[a+5],w[a+6]) : sampler(1,1,1,1,0);
      if (images[i]!==image) {
        gl.activeTexture(gl.TEXTURE0+i);
        gl.bindTexture(gl.TEXTURE_2D,image||white);
        images[i]=image;
      }
      if (filters[i]!==s) {
        gl.bindSampler(i,s);
        filters[i]=s;
      }
      const op=active ? w[a+7] : 0;
      if (op===rgb[b] && same(w,a+7,a+36)) continue;
      changed=true;
      rgb[b]=op; rgb[b+1]=w[a+8]; rgb[b+2]=w[a+9]; rgb[b+3]=w[a+13];
      alpha[b]=w[a+10]; alpha[b+1]=w[a+11]; alpha[b+2]=w[a+12]; alpha[b+3]=w[a+14];
      sources[i]=w[a+15]; transforms[i]=w[a+16]; results[i]=w[a+18];
      color(w[a+17],constantColor,b);
      matrices.set(f.subarray(a+20,a+36),i*16);
    }
    if (!changed) return;
    gl.uniform4iv(u.coordSource,sources); gl.uniform4iv(u.coordTransform,transforms);
    gl.uniformMatrix4fv(u.texMatrix,false,matrices);
    gl.uniform4fv(u.constantColor,constantColor);
    gl.uniform4iv(u.rgbOp,rgb); gl.uniform4iv(u.alphaOp,alpha);
    gl.uniform4iv(u.resultArg,results);
  }

  function endDraws() {
    if (!bound) return;
    bound=false;
    lastLength=0;
    for (let i=3;i>=0;i--) {
      gl.activeTexture(gl.TEXTURE0+i);
      gl.bindTexture(gl.TEXTURE_2D,null);
      gl.bindSampler(i,null);
      images[i]=filters[i]=undefined;
    }
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,null);
    gl.bindBuffer(gl.ARRAY_BUFFER,null);
    gl.bindVertexArray(null);
    gl.useProgram(null);
    gl.depthMask(true);
    gl.disable(gl.DEPTH_TEST);
    gl.disable(gl.CULL_FACE);
  }

  function draw(bytes,viewport,deferCheck) {
    const w=new Uint32Array(bytes.buffer,bytes.byteOffset,bytes.byteLength/4);
    const f=new Float32Array(bytes.buffer,bytes.byteOffset,452);
    const vb=objects.get(w[0]),ib=w[1] && objects.get(w[1]);
    if (vb?.kind!==1 || (w[1] && !ib?.indices) || w[10]>8 || !w[12] || w[12]>3 ||
        w[23]>8 || w[24]>255 || w[25]>8) throw invalid("Invalid fixed-function binding");
    const {fvf,stride,offset,kind,first,elements,coords,attributes}=fixedGeometry(w,vb.size,ib?.indices,objects);
    const checkDraw=state && deferCheck || checkError;
    if (!state) {
      state=createProgram(gl);
    }
    if (!bound) {
      gl.useProgram(state.program);
      gl.bindVertexArray(vao);
      bound=true;
    }
    let ok=false;
    try {
      if (!same(w,10,13)) {
        if (!w[10]) gl.disable(gl.DEPTH_TEST);
        if (w[12]===1) gl.disable(gl.CULL_FACE);
        if (w[10]) {
          gl.enable(gl.DEPTH_TEST);
          gl.depthFunc(depthFuncs[w[10]]);
          gl.depthMask(!!w[11]);
        }
        if (w[12]!==1) {
          // The top row of the D3D surface occupies GL row zero, inverting winding.
          gl.enable(gl.CULL_FACE);
          gl.cullFace(w[12]===2 ? gl.FRONT : gl.BACK);
        }
      }
      setUniforms(state.uniforms,w,f,viewport);
      if (w.length!==lastLength || !same(w,0,5) || !same(w,452,w.length)) {
        gl.bindBuffer(gl.ARRAY_BUFFER,vb.buffer);
        let at=offset;
        function attribute(slot,count,packed=false) {
          if (count) {
            const input=attributes?.[slot];
            if (input) gl.bindBuffer(gl.ARRAY_BUFFER,input.buffer);
            gl.enableVertexAttribArray(slot);
            gl.vertexAttribPointer(slot,count,packed ? gl.UNSIGNED_BYTE : gl.FLOAT,packed,
              input?.stride??stride,input?.offset??at);
            at+=packed ? 4 : 4*count;
          } else {
            gl.disableVertexAttribArray(slot);
            const v=slot===2 ? 1 : 0;
            gl.vertexAttrib4f(slot,v,v,v,1);
          }
        }
        attribute(0,fvf&4 ? 4 : 3);
        attribute(1,fvf&16 ? 3 : 0);
        // D3DLVERTEX reserves this slot. D3D8/9 use it for point size.
        if (fvf&32) at+=4;
        attribute(2,fvf&64 ? 4 : 0,true);
        attribute(3,fvf&128 ? 4 : 0,true);
        for (let i=0;i<4;i++) attribute(4+i,coords[i]??0);
        gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,ib ? ib.buffer : null);
      }
      if (ib) {
        const size=ib.indices.BYTES_PER_ELEMENT;
        gl.drawElements(modes[kind],elements,size===2 ? gl.UNSIGNED_SHORT : gl.UNSIGNED_INT,first*size);
      } else gl.drawArrays(modes[kind],first,elements);
      checkDraw("D3D9 fixed-function draw");
      if (deferCheck) {
        last.set(w);
        lastLength=w.length;
      }
      ok=true;
    } finally {
      if (!deferCheck || !ok) endDraws();
    }
  }
  function dispose() {
    endDraws();
    for (const obj of objects.values()) destroy(obj);
    objects.clear();
    for (const s of samplers.values()) gl.deleteSampler(s);
    samplers.clear();
    gl.deleteTexture(white);
    gl.deleteVertexArray(vao);
    if (state) gl.deleteProgram(state.program);
  }
  function renderTexture(name) {
    const entry=objects.get(name);
    if (!entry?.renderable) throw invalid("Unknown D3D9 render texture");
    return entry;
  }
  return {upload,update,release,target,depthTarget,renderTexture,draw,endDraws,dispose};
}
