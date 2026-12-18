// Classic worker, loaded on first GDI+ text use. Layout and drawing share the
// same Canvas font selection and line breaks. Only a clipped, tightly bounded
// raster crosses into guest memory. All HDC operations remain in the guest.
function graphicsTextPacket(packet,readText,store,mode) {
  const view=new DataView(packet.buffer,packet.byteOffset,packet.byteLength);
  const u=i=>view.getUint32(i,true), f=i=>view.getFloat32(i,true), ptr=i=>view.getBigUint64(i,true);
  const count=u(24), em=f(28), style=u(32), flags=u(36), align=u(40), lineAlign=u(44);
  const hotkey=u(48), trim=u(52), color=u(56);
  const [x,y,w,h]=[64,68,72,76].map(f);
  if (count>16384 || !(em>0 && em<=1024) || align>2 || lineAlign>2 ||
      ![x,y,w,h].every(v=>Number.isFinite(v) && Math.abs(v)<=0x1000000) || w<0 || h<0) return false;
  const face=readText(ptr(0),32).split('\0',1)[0].replace(/[\x00-\x1f"\\]/g,'');
  const font=(style&2?'italic ':'')+(style&1?'bold ':'')+em+'px "'+face+'", sans-serif';
  const canvas=new OffscreenCanvas(1,1);
  const ctx=canvas.getContext('2d',{willReadFrequently:true});
  if (!ctx) return false;
  ctx.font=font;
  const metrics=ctx.measureText('Mg');
  const ascent=metrics.fontBoundingBoxAscent, step=Math.max(1,ascent+metrics.fontBoundingBoxDescent);
  if (mode===2) {
    // Font bounds relative to the baseline, in the requested em size.
    view.setFloat32(84,-ascent,true);
    view.setFloat32(92,step,true);
    return true;
  }
  const text=readText(ptr(8),count).split('\0',1)[0];
  const pad=flags&4 ? 0 : em/6;
  const available=w ? Math.max(0,w-2*pad) : Infinity;
  const noWrap=flags&0x1000, noClip=flags&0x4000;
  const limit=h ? (flags&0x2000 ? Math.floor(h/step) : Math.ceil(h/step)) : Infinity;
  const lines=[];
  let fitted=0;
  const measure=str=>ctx.measureText(str).width;
  const visible=str=>(flags&0x800) ? str : str.trimEnd();
  // Exponentially bound the search first. Narrow rectangles must not require
  // measuring every suffix of a long string.
  function fit(str,width) {
    let low=0, high=1;
    while (high<str.length && measure(str.slice(0,high))<=width) { low=high; high*=2; }
    high=Math.min(high,str.length);
    while (low<high) {
      const mid=Math.ceil((low+high)/2);
      if (measure(str.slice(0,mid))<=width) low=mid;
      else high=mid-1;
    }
    if (low<str.length && low && /[\ud800-\udbff]/.test(str[low-1])) --low;
    return low;
  }
  for (const paragraph of text.matchAll(/([^\r\n]*)(\r\n?|\n|$)/g)) {
    if (lines.length>=limit || !paragraph[0]) break;
    const raw=paragraph[1];
    const keys=[], end=[];
    let str='';
    for (let i=0;i<raw.length;++i) {
      if (hotkey && raw[i]==='&') {
        if (++i===raw.length) break;
        if (hotkey===1 && raw[i]!=='&') keys.push(str.length);
      }
      str+=raw[i];
      end.push(i+1);
    }
    let pos=0;
    do {
      const rest=str.slice(pos);
      let length=noWrap || !w ? rest.length : fit(rest,available);
      if (length<rest.length) {
        const word=rest.lastIndexOf(' ',length);
        if (word>0) length=word+1;
        else if (!length) length=rest.codePointAt(0)>65535 ? 2 : 1;
      }
      let run=visible(rest.slice(0,length));
      if (noWrap && w && trim && measure(run)>available) {
        const suffix=trim>=3 ? '…' : '';
        length=fit(run,available-measure(suffix));
        if (trim===2 || trim===4) {
          const word=run.lastIndexOf(' ',length);
          if (word>0) length=word;
        }
        run=visible(run.slice(0,length))+suffix;
      }
      lines.push({run,width:measure(run),keys:keys.filter(k=>k>=pos && k<pos+length).map(k=>k-pos)});
      pos+=length;
      fitted=paragraph.index+(pos>=str.length ? paragraph[0].length : (end[pos-1]||0));
      if (noWrap) break;
    } while (pos<str.length && lines.length<limit);
  }
  const offset=(space,extent,alignment)=>(space-extent)*alignment/2;
  const height=step*lines.length;
  const width=lines.reduce((a,b)=>Math.max(a,b.width+2*pad),0);
  const bx=x+offset(w,width,align), by=y+offset(h,height,lineAlign);
  const left=Math.floor(!noClip && w ? Math.max(x,bx) : bx);
  const top=Math.floor(!noClip && h ? Math.max(y,by) : by);
  const cols=width ? Math.max(0,Math.ceil(!noClip && w ? Math.min(x+w,bx+width) : bx+width)-left) : 0;
  const rows=height ? Math.max(0,Math.ceil(!noClip && h ? Math.min(y+h,by+height) : by+height)-top) : 0;
  if (!mode) {
    [bx,by,width,height].forEach((v,i)=>view.setFloat32(80+i*4,v,true));
    [fitted,lines.length,left,top,cols,rows].forEach((v,i)=>view.setInt32(96+i*4,v,true));
    return true;
  }
  if (!rows || !cols || rows>16384 || cols>16384 || rows*cols>4194304 || !ptr(16) ||
      rows*cols*4!==u(60) || cols!==u(112) || rows!==u(116)) return false;
  canvas.width=cols;
  canvas.height=rows;
  ctx.font=font;
  ctx.textAlign='left';
  ctx.direction=flags&1 ? 'rtl' : 'ltr';
  ctx.fillStyle='#'+(color&0xffffff).toString(16).padStart(6,'0');
  ctx.globalAlpha=(color>>>24)/255;
  const thickness=Math.max(1,Math.round(em/16));
  for (let i=0;i<lines.length;++i) {
    const line=lines[i], dx=x+offset(w,line.width+2*pad,align)+pad-left, dy=by+i*step+ascent-top;
    ctx.fillText(line.run,dx,dy);
    if (style&4) ctx.fillRect(dx,dy+1,line.width,thickness);
    if (style&8) ctx.fillRect(dx,dy-em*0.32,line.width,thickness);
    for (const key of line.keys)
      ctx.fillRect(dx+measure(line.run.slice(0,key)),dy+1,measure(line.run[key]),thickness);
  }
  const pixels=ctx.getImageData(0,0,cols,rows).data;
  for (let i=0;i<pixels.length;i+=4) {
    const red=pixels[i]; pixels[i]=pixels[i+2]; pixels[i+2]=red;
  }
  store(ptr(16),pixels);
  return true;
}
