// SPDX-License-Identifier: MIT
// The packed DirectComposition factory contains a binding directory followed
// by a table of Direct2D effects. GUIDs are in Windows memory byte order.
const types=new Map([
  ['519ffc48acf6f1488b583b28ac46f76d','composite'],
  ['696deb1fe62fc94a8c581d7f93e7a6a5','blur'],
  ['203cc26169ae8e4d94cf50078df638f2','flood'],
  ['7bb7c581f813dd4cad20c890547ac65d','blend'],
  ['c0492d2acf4ac7438c6a7c4a27874d27','border'],
  ['a4791d8128de54448094c64685f8bd4c','opacity'],
]);
const unit=x=>x>=0 && x<=1;
const hex=b=>b.toString(16).padStart(2,'0');

export function decodeCompositionEffect({program,inputs,colors}) {
  if (!(program instanceof Uint8Array) || program.length>65536 || program.length<24 ||
      !inputs.length || inputs.length>8) return null;
  const view=new DataView(program.buffer,program.byteOffset,program.byteLength);
  let pos=0;
  const u32=()=>{pos+=4;return view.getUint32(pos-4,true);};
  const float=()=>{pos+=4;return view.getFloat32(pos-4,true);};
  const nodes=[];
  try {
    // Each pass lists its nodes in execution order, then a table of
    // input slots and a one-byte flag. References of kind 3 name passes.
    if (u32()!==inputs.length) return null;
    pos+=5*inputs.length;
    const passes=u32(),outputs=[];
    if (!passes || passes>32) return null;
    let total=0;
    for (let j=0;j<passes;j++) {
      const size=u32();
      if (!size || total+size>32) return null;
      for (let k=0;k<size;k++) if (u32()!==total++) return null;
      outputs.push(total-1);
      const slots=u32();
      if (slots>8) return null;
      pos+=8*slots+1;
    }
    const count=u32();
    if (count!==total) return null;
    for (let index=0;index<count;index++) {
      const type=types.get(Array.from(program.subarray(pos,pos+16),hex).join(''));
      pos+=16;
      const flags=u32(),n=u32(),refs=[];
      if (!type || flags>2 || n>8) return null;
      for (let j=0;j<n;j++) {
        const kind=u32(),id=u32();
        if (kind===1 && id<index) refs.push(id);
        else if (kind===3 && outputs[id]<index) refs.push(outputs[id]);
        else if (kind===2 && id<inputs.length) refs.push(-1-id);
        else return null;
      }
      pos+=2; // packed property flags
      const node={type,refs};
      if (type==='flood') {
        node.color=[float(),float(),float(),float()];
        if (n || !node.color.every(unit)) return null;
      } else if (type==='blur') {
        const property=u32();
        node.sigma=float();
        node.optimization=u32();
        node.border=u32();
        if (n!==1 || property!==0 || !(node.sigma>=0 && node.sigma<=128) ||
            node.optimization>2 || node.border>1) return null;
      } else if (type==='border') {
        pos+=2;
        if (n!==1 || u32()!==1 || u32()!==1) return null; // wrap on both axes
      } else if (type==='opacity') {
        node.alpha=float();
        if (n!==1 || !unit(node.alpha) || u32()!==0) return null;
      } else {
        node.mode=u32();
        if (type==='blend' ? n!==2 || ![22,23].includes(node.mode) :
            !n || (node.mode!==0 && !(node.mode===10 && n===1))) return null;
      }
      nodes.push(node);
    }
    const bindings=u32();
    if (bindings>32 || pos+bindings*16!==program.length) return null;
    for (let i=0;i<bindings;i++) {
      const node=nodes[u32()],property=u32(),kind=u32(),format=u32();
      if (node?.type!=='flood' || property!==0 || kind!==70 || format!==10) return null;
      if (colors[i]) {
        if (colors[i].length!==4 || !colors[i].every(unit)) return null;
        node.color=colors[i];
      }
    }
    return nodes;
  } catch (e) {
    if (e instanceof RangeError) return null;
    throw e;
  }
}

// Resolve backdrop inputs at paint time. Only pixels below this visual in
// the current composition target participate, never the host desktop.
export function renderCompositionEffect(effect,target,mask,x,y,backplate,texture,pad) {
  const nodes=decodeCompositionEffect(effect);
  const {width:w,height:h}=mask;
  if (!nodes || w*h*(nodes.length+1)>16*1024*1024) return null;
  const scratch=[],results=[],sources=[];
  let output=null;
  function surface() {
    const canvas=new OffscreenCanvas(w,h);
    scratch.push(canvas);
    return canvas.getContext('2d');
  }
  function source(ref) {
    if (ref>=0) return results[ref];
    const id=-ref-1,input=effect.inputs[id];
    if (sources[id]) return sources[id];
    if (!input.backdrop) return sources[id]=texture(input);
    const ctx=surface();
    if (!ctx) return null;
    if (backplate) {
      ctx.fillStyle=backplate;
      ctx.fillRect(0,0,w,h);
    }
    ctx.drawImage(target,-x,-y);
    return sources[id]=ctx.canvas;
  }
  try {
    for (const node of nodes) {
      const images=node.refs.map(source);
      if (images.some(image=>!image)) return null;
      const ctx=surface();
      if (!ctx) return null;
      const first=images[0];
      switch (node.type) {
        case 'flood': {
          const [r,g,b,a]=node.color;
          ctx.fillStyle=`rgba(${r*255},${g*255},${b*255},${a})`;
          ctx.fillRect(0,0,w,h);
          break;
        }
        case 'border': {
          const pattern=ctx.createPattern(first,'repeat');
          if (!pattern) return null;
          ctx.fillStyle=pattern;
          ctx.fillRect(0,0,w,h);
          break;
        }
        case 'blur': {
          if (!('filter' in ctx)) return null;
          const skirt=node.border ? Math.ceil(3*node.sigma) : 0;
          const image=skirt ? pad(first,skirt) : {canvas:first,x:0,y:0};
          if (!image) return null;
          ctx.filter=`blur(${node.sigma}px)`;
          ctx.drawImage(image.canvas,-image.x,-image.y);
          ctx.filter='none';
          break;
        }
        case 'opacity':
          ctx.globalAlpha=node.alpha;
          ctx.drawImage(first,0,0);
          ctx.globalAlpha=1;
          break;
        case 'blend':
          ctx.drawImage(first,0,0);
          ctx.globalCompositeOperation=node.mode===22 ? 'color' : 'luminosity';
          ctx.drawImage(images[1],0,0);
          break;
        case 'composite':
          for (const image of images) ctx.drawImage(image,0,0);
          break;
      }
      results.push(ctx.canvas);
    }
    const last=results.at(-1).getContext('2d');
    last.globalCompositeOperation='destination-in';
    last.drawImage(mask,0,0);
    output=last.canvas;
    return output;
  } finally {
    for (const image of scratch) if (image!==output) image.width=0;
  }
}
