import {createStreamStretch} from "./stream-stretch.js";

// OpenAL 1.1 playback on the same AudioContext as WinMM and DirectSound.
// The browser owns immutable PCM samples and mixes the active voices.
// https://www.openal.org/documentation/openal-1.1-specification.pdf
// Shared numerically with enum command in wine/wow64/openal32.c.
export const ALCommand=Object.freeze({
  create:1,destroy:2,suspend:3,process:4,genSources:5,genBuffers:6,deleteSources:7,deleteBuffers:8,
  isSource:9,isBuffer:10,bufferData:11,getBuffer:12,setSource:13,getSource:14,setListener:15,
  getListener:16,setGlobal:17,getGlobal:18,play:19,pause:20,stop:21,rewind:22,queue:23,unqueue:24,
});

const badName=0xa001,badEnum=0xa002,badValue=0xa003,badOperation=0xa004,noMemory=0xa005;
const relative=0x202,inner=0x1001,outer=0x1002,pitch=0x1003,position=0x1004,direction=0x1005,
  velocity=0x1006,looping=0x1007,buffer=0x1009,gain=0x100a,minGain=0x100d,maxGain=0x100e,
  orientation=0x100f,state=0x1010,initial=0x1011,playing=0x1012,paused=0x1013,stopped=0x1014,
  queued=0x1015,processed=0x1016,reference=0x1020,rolloff=0x1021,outerGain=0x1022,
  maxDistance=0x1023,secOffset=0x1024,sampleOffset=0x1025,byteOffset=0x1026,
  sourceType=0x1027,fixed=0x1028,streaming=0x1029,undetermined=0x1030;
const doppler=0xc000,velocityScale=0xc001,speedOfSound=0xc003,distanceModel=0xd000;
const unit=[0,0,0],axes=[0,0,-1,0,1,0];
const clamp=(x,min,max)=>Math.min(max,Math.max(min,x));
const dot=(a,b)=>a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
const norm=a=>Math.hypot(a[0],a[1],a[2]);

function source() {
  return {
    props:{[relative]:0,[inner]:360,[outer]:360,[pitch]:1,[position]:unit,[direction]:unit,
      [velocity]:unit,[looping]:0,[gain]:1,[minGain]:0,[maxGain]:1,[reference]:1,
      [rolloff]:1,[outerGain]:0,[maxDistance]:3.4028234663852886e38},
    state:initial,type:undetermined,buffers:[],active:new Set(),cursor:0,time:0,rate:1,end:0,
  };
}
function distanceGain(p,model,d) {
  const ref=p[reference],max=p[maxDistance],factor=p[rolloff];
  if (!model || !factor) return 1;
  if (model%2===0) {
    if (max<ref) return 1;
    d=clamp(d,ref,max);
  }
  if (model<=0xd002) {
    const denominator=ref+factor*(d-ref);
    return denominator>0 ? ref/denominator : 1;
  }
  if (model<=0xd004) return max===ref ? 1 : 1-factor*(Math.min(d,max)-ref)/(max-ref);
  return ref && d ? (d/ref)**(-factor) : 1;
}
function mix(ctx,s) {
  const p=s.props,l=ctx.listener,g=ctx.global;
  let level=p[gain],pan=0,rate=p[pitch];
  // Only mono buffers are spatial. Calculate in the listener's space so
  // contexts in unrelated processes never change the global AudioListener.
  if (s.buffers[0]?.channels===1) {
    const local=p[relative],o=local ? axes : l[orientation];
    const d=p[position].map((x,i)=>local ? x : x-l[position][i]);
    const distance=norm(d);
    level*=distanceGain(p,g[distanceModel],distance);
    if (distance) {
      const right=[o[1]*o[5]-o[2]*o[4],o[2]*o[3]-o[0]*o[5],o[0]*o[4]-o[1]*o[3]];
      const axis=norm(right);
      if (axis) pan=clamp(dot(d,right)/(axis*distance),-1,1);
      const dir=p[direction],len=norm(dir);
      if (len && p[inner]<360) {
        const angle=2*Math.acos(clamp(-dot(dir,d)/(len*distance),-1,1))*180/Math.PI;
        if (angle>p[inner]) level*=angle>=p[outer] ? p[outerGain] :
          1+(p[outerGain]-1)*(angle-p[inner])/(p[outer]-p[inner]);
      }
      if (g[doppler]) {
        const speed=g[speedOfSound]*g[velocityScale],factor=g[doppler]/distance;
        const listener=local ? 0 : dot(l[velocity],d)*factor;
        const emitter=dot(p[velocity],d)*factor;
        rate*=clamp((speed+listener)/Math.max(speed*0.001,speed+emitter),0.001,1000);
      }
    }
  }
  if (s.type===streaming) rate*=ctx.streamRate;
  return {pan,rate,volume:l[gain]*clamp(level,p[minGain],p[maxGain])};
}

export function createOpenAL(audio,output,decode,streamRate=1) {
  const stretch=createStreamStretch(audio);
  const contexts=new Map();
  function discard(s) {
    for (const node of s.active) {
      stretch.release(node);
      node.onended=null;
      node.stop();
      node.disconnect();
    }
    s.active.clear();
    s.volume?.disconnect();
    s.pan?.disconnect();
    s.volume=s.pan=undefined;
  }
  function release(pid) {
    for (const [key,ctx] of contexts) if (pid===undefined || ctx.pid===pid) {
      for (const s of ctx.sources.values()) discard(s);
      contexts.delete(key);
    }
  }
  function duration(s) { return s.buffers.reduce((n,b)=>n+b.seconds,0); }
  function update(ctx,s) {
    if (s.state!==playing || ctx.suspended) return;
    const now=audio.currentTime;
    s.cursor+=Math.max(0,now-s.time)*s.rate;
    s.time=now;
    const length=duration(s);
    if (s.cursor<length) return;
    if (length && s.props[looping]) s.cursor%=length;
    else {
      s.state=stopped;
      s.cursor=0;
      discard(s);
    }
  }
  function completed(s) {
    if (s.props[looping] || s.state===initial) return 0;
    if (s.state===stopped) return s.buffers.length;
    let n=0,time=0;
    for (const b of s.buffers) {
      time+=b.seconds;
      if (time>s.cursor) break;
      n++;
    }
    return n;
  }
  function append(ctx,s,b,offset) {
    if (!b.seconds) return;
    const node=audio.createBufferSource();
    const factor=stretch.prepare(node,b,s.type===streaming ? ctx.streamRate : 1);
    node.loop=!!s.props[looping] && s.buffers.length===1;
    node.playbackRate.value=s.rate*b.frequency/b.samples.sampleRate*factor;
    node.connect(s.volume);
    s.active.add(node);
    node.onended=()=>{
      stretch.release(node);
      node.disconnect();
      if (!s.active.delete(node) || s.active.size) return;
      update(ctx,s);
      if (s.state===playing && s.props[looping]) schedule(ctx,s);
    };
    node.start(s.end,offset*b.frequency/b.samples.sampleRate*factor);
    s.end+=(b.seconds-offset)/s.rate;
  }
  function schedule(ctx,s) {
    discard(s);
    if (s.state!==playing || ctx.suspended) return;
    if (!duration(s)) { s.state=stopped; s.cursor=0; return; }
    const {pan,rate,volume}=mix(ctx,s);
    s.volume=audio.createGain();
    s.pan=audio.createStereoPanner();
    s.volume.connect(s.pan).connect(output);
    s.volume.gain.value=volume;
    s.pan.pan.value=pan;
    s.rate=rate;
    s.end=s.time=audio.currentTime;
    let offset=s.cursor;
    for (const b of s.buffers) {
      if (offset>=b.seconds) { offset-=b.seconds;continue; }
      append(ctx,s,b,offset);
      offset=0;
    }
  }
  function remix(ctx,s) {
    if (s.state!==playing || ctx.suspended) return;
    update(ctx,s);
    if (s.state!==playing) return;
    const {pan,rate,volume}=mix(ctx,s);
    s.volume.gain.value=volume;
    s.pan.pan.value=pan;
    if (s.rate===rate) return;
    // Streams are scheduled at absolute times. Change pitch in place for
    // static sounds, rescheduling future nodes only for a queued stream.
    if (s.type===streaming) { schedule(ctx,s); return; }
    s.rate=rate;
    const b=s.buffers[0];
    for (const node of s.active) node.playbackRate.value=rate*b.frequency/b.samples.sampleRate;
  }
  function control(ctx,s,cmd) {
    update(ctx,s);
    if (cmd===ALCommand.play) {
      if (s.state===playing) s.cursor=0;
      s.state=playing;
      schedule(ctx,s);
    } else if (cmd===ALCommand.pause) {
      if (s.state===playing) { s.state=paused;discard(s); }
    } else {
      if (cmd===ALCommand.rewind || s.state!==initial) s.state=cmd===ALCommand.rewind ? initial : stopped;
      s.cursor=0;
      discard(s);
    }
  }
  function setSource(ctx,s,key,values) {
    const v=values[0],p=s.props;
    update(ctx,s);
    if (key===buffer) {
      if (s.state===playing || s.state===paused) return badOperation;
      const b=ctx.buffers.get(v);
      if (v && !b) return badValue;
      s.buffers=b ? [b] : [];
      s.type=b ? fixed : undetermined;
      s.cursor=0;
      return 0;
    }
    if (key>=secOffset && key<=byteOffset) {
      const b=s.buffers[0];
      if (!b || v<0) return badValue;
      const offset=key===secOffset ? v : (key===sampleOffset ? v : Math.floor(v/b.frameBytes))/b.frequency;
      if (offset>=duration(s)) return badValue;
      s.cursor=offset;
      schedule(ctx,s);
      return 0;
    }
    if (!Object.hasOwn(p,key)) return badEnum;
    switch (key) {
      case relative: case looping: if (v!==0 && v!==1) return badValue;break;
      case inner: case outer: if (v<0 || v>360) return badValue;break;
      case minGain: case maxGain: case outerGain: if (v<0 || v>1) return badValue;break;
      case pitch: if (v<=0) return badValue;break;
      case gain: case reference: case rolloff: case maxDistance: if (v<0) return badValue;break;
    }
    if (p[key]!==v) {
      p[key]=values.length===1 ? v : values;
      if (key===looping) schedule(ctx,s);
      else remix(ctx,s);
    }
    return 0;
  }
  function getSource(ctx,s,key) {
    update(ctx,s);
    switch (key) {
      case state: return s.state;
      case sourceType: return s.type;
      case queued: return s.buffers.length;
      case processed: return completed(s);
      case buffer: return s.type===fixed ? s.buffers[0].id : 0;
      case secOffset: return s.cursor;
      case sampleOffset: return s.cursor*(s.buffers[0]?.frequency??0);
      case byteOffset: return Math.floor(s.cursor*(s.buffers[0]?.frequency??0))*(s.buffers[0]?.frameBytes??0);
      default: return s.props[key];
    }
  }
  function queue(ctx,s,ids) {
    if (s.type===fixed) return badOperation;
    const items=ids.map(id=>ctx.buffers.get(id));
    const format=s.buffers[0]??items[0];
    if (items.some(b=>!b)) return badName;
    if (items.some(b=>b.format!==format.format || b.frequency!==format.frequency)) return badOperation;
    update(ctx,s);
    s.type=streaming;
    for (const b of items) s.buffers.push(b);
    if (s.state===playing && !ctx.suspended) {
      if (s.props[looping]) schedule(ctx,s);
      else for (const b of items) append(ctx,s,b,0);
    }
    return 0;
  }
  function used(ctx,b) {
    for (const s of ctx.sources.values()) if (s.buffers.includes(b)) return true;
    return false;
  }
  function request({pid,context,command,object,param,option,bytes,reply}) {
    const key=pid+'/'+context;
    let ctx=contexts.get(key);
    if (command===ALCommand.create) {
      if (ctx) return badOperation;
      contexts.set(key,{pid,streamRate,sources:new Map(),buffers:new Map(),next:1,
        listener:{[gain]:1,[position]:unit,[velocity]:unit,[orientation]:axes},
        global:{[doppler]:1,[velocityScale]:1,[speedOfSound]:343.3,[distanceModel]:0xd002}});
      return 0;
    }
    if (!ctx) return badOperation;
    const {sources,buffers}=ctx;
    const s=sources.get(object),b=buffers.get(object);
    const out=reply && new Int32Array(reply);
    const ids=()=>bytes ? Array.from(new Uint32Array(bytes.buffer,bytes.byteOffset,bytes.byteLength/4)) : [];
    const values=()=>{
      const type=option ? Float32Array : Int32Array;
      return bytes ? Array.from(new type(bytes.buffer,bytes.byteOffset,bytes.byteLength/4)) : [];
    };
    function write(value) {
      if (value===undefined) return badEnum;
      const list=Array.isArray(value) ? value : [value];
      if (!out || list.length!==out.length) return badValue;
      const target=option ? new Float32Array(reply) : out;
      target.set(list);
      return 0;
    }
    switch (command) {
      case ALCommand.destroy:
        for (const voice of sources.values()) discard(voice);
        contexts.delete(key);
        return 0;
      case ALCommand.suspend: case ALCommand.process: {
        const suspend=command===ALCommand.suspend;
        if (!!ctx.suspended===suspend) return 0;
        if (suspend) for (const voice of sources.values()) { update(ctx,voice);discard(voice); }
        ctx.suspended=suspend;
        if (!suspend) for (const voice of sources.values()) schedule(ctx,voice);
        return 0;
      }
      case ALCommand.genSources: case ALCommand.genBuffers: {
        const voices=command===ALCommand.genSources;
        const map=voices ? sources : buffers;
        if (!out || out.length+map.size>(voices ? 256 : 65536)) return noMemory;
        for (let i=0;i<out.length;i++) {
          const id=ctx.next++;
          map.set(id,voices ? source() : {id,seconds:0,size:0,frequency:0,bits:0,channels:0});
          out[i]=id;
        }
        return 0;
      }
      case ALCommand.deleteSources: case ALCommand.deleteBuffers: {
        const voices=command===ALCommand.deleteSources;
        const map=voices ? sources : buffers;
        const list=new Set(ids());
        for (const id of list) {
          if (!voices && !id) continue;
          if (!map.has(id)) return badName;
          if (!voices && used(ctx,map.get(id))) return badOperation;
        }
        for (const id of list) {
          if (voices) discard(map.get(id));
          map.delete(id);
        }
        return 0;
      }
      case ALCommand.isSource: return write(+!!s);
      case ALCommand.isBuffer: return write(+!!b);
      case ALCommand.bufferData: {
        if (!b) return badName;
        if (used(ctx,b)) return badOperation;
        if (param<0x1100 || param>0x1103) return badEnum;
        const channels=param&2 ? 2 : 1,bits=param&1 ? 16 : 8;
        const frameBytes=channels*bits/8,size=bytes?.length??0;
        if (!option || size%frameBytes) return badValue;
        const samples=size ? decode(bytes,channels,bits,option) : undefined;
        Object.assign(b,{format:param,frequency:option,channels,bits,frameBytes,size,samples,seconds:size/frameBytes/option});
        return 0;
      }
      case ALCommand.getBuffer:
        if (!b) return badName;
        return write([b.frequency,b.bits,b.channels,b.size][param-0x2001]);
      case ALCommand.setSource: case ALCommand.setListener: case ALCommand.setGlobal: {
        const v=values();
        const width=param===orientation ? 6 : param===position || param===direction || param===velocity ? 3 : 1;
        if (v.length!==width || !v.every(Number.isFinite)) return badValue;
        if (command===ALCommand.setSource) return s ? setSource(ctx,s,param,v) : badName;
        const map=command===ALCommand.setListener ? ctx.listener : ctx.global;
        if (!Object.hasOwn(map,param)) return badEnum;
        if (param===distanceModel && v[0]!==0 && (v[0]<0xd001 || v[0]>0xd006)) return badValue;
        if ((param===speedOfSound || param===velocityScale) && v[0]<=0) return badValue;
        if ((param===gain || param===doppler) && v[0]<0) return badValue;
        map[param]=v.length===1 ? v[0] : v;
        for (const voice of sources.values()) remix(ctx,voice);
        return 0;
      }
      case ALCommand.getSource: return s ? write(getSource(ctx,s,param)) : badName;
      case ALCommand.getListener: return write(ctx.listener[param]);
      case ALCommand.getGlobal: return write(ctx.global[param]);
      case ALCommand.play: case ALCommand.pause: case ALCommand.stop: case ALCommand.rewind: {
        const list=ids();
        if (!list.every(id=>sources.has(id))) return badName;
        for (const id of list) control(ctx,sources.get(id),command);
        return 0;
      }
      case ALCommand.queue: return s ? queue(ctx,s,ids()) : badName;
      case ALCommand.unqueue: {
        if (!s) return badName;
        update(ctx,s);
        if (!out || s.type!==streaming || out.length>completed(s)) return badValue;
        const removed=s.buffers.splice(0,out.length);
        for (const [i,item] of removed.entries()) {
          out[i]=item.id;
          s.cursor=Math.max(0,s.cursor-item.seconds);
        }
        return 0;
      }
      default: return badEnum;
    }
  }
  function paceStreams(rate) {
    streamRate=rate;
    for (const ctx of contexts.values()) {
      ctx.streamRate=rate;
      for (const s of ctx.sources.values()) if (s.type===streaming) remix(ctx,s);
    }
  }
  function canUpdate({pid,context,object}) {
    const ctx=contexts.get(pid+'/'+context),s=ctx?.sources.get(object);
    // Streams can reschedule buffers and allocate on a rate change.
    // A static source only adjusts existing AudioParams. Even the
    // maximum Doppler multiplier must give a finite float rate.
    if (!s || s.type===streaming) return false;
    // Unclamped exponential attenuation can overflow at short distances
    // even for finite vectors. Keep these setters with the audio owner.
    const model=ctx.global[distanceModel];
    if (model>0xd004 && model<0xd006) return false;
    if (s.state===playing && !ctx.suspended && !(s.volume && s.pan && s.active.size)) return false;
    const sample=s.buffers[0];
    return !sample?.seconds ||
      Number.isFinite(Math.fround(s.props[pitch]*1000*sample.frequency/sample.samples.sampleRate));
  }
  function updateSpatial(pid,context,object,param,vector) {
    // The owner drains before changing a source's identity, format
    // or pitch. Admission already checked the property and all values.
    const ctx=contexts.get(pid+'/'+context),s=ctx.sources.get(object);
    s.props[param]=vector;
    remix(ctx,s);
  }
  return {request,release,paceStreams,canUpdate,updateSpatial};
}

// Serialized into both classic workers. Per process, the audio owner
// grants a live source the right to accept finite position and velocity
// vectors without querying the mixer on every setter. Only the audio
// owner consumes the FIFO and changes the grants.
export function createOpenALUpdates(words,trace=false) {
  const count=32,mask=2*count-1,stride=8,base=12,slots=128;
  const write=0,read=1,writer=2,notified=3,traced=4;
  if (!words) {
    words=new Int32Array(new SharedArrayBuffer((base+slots*2+count*stride)*4));
    words[traced]=+trace;
  }
  const grants=new BigUint64Array(words.buffer,(base+count*stride)*4,slots);
  const timed=!!words[traced];
  function tick() { return ((performance.timeOrigin+performance.now())*1000)>>>0; }
  function key(q) { return (BigInt(q.context>>>0)<<32n) | BigInt(q.object>>>0); }
  function grant(q) {
    Atomics.store(grants,q.object&(slots-1),key(q));
  }
  function revoke(q) {
    if (q) Atomics.store(grants,q.object&(slots-1),0n);
    else for (let i=0;i<slots;i++) Atomics.store(grants,i,0n);
    // Invalidate any in-progress publication without moving the head.
    // A successful earlier CAS is visible to the following drain.
    Atomics.add(words,write,mask+1);
  }
  function publish(q,port) {
    if (!q.object || (q.param!==0x1004 && q.param!==0x1006) || q.bytes?.byteLength!==12 ||
        q.reply || q.option>>>1 || (q.bytes.byteOffset&3) ||
        Atomics.compareExchange(words,writer,0,1)) return false;
    try {
      // No producer blocks on another guest thread. Contention, an
      // ineligible source, and a full queue take the synchronous path.
      const n=Atomics.load(words,write);
      if (((n-Atomics.load(words,read))&mask)>=count ||
          Atomics.load(grants,q.object&(slots-1))!==key(q)) return false;
      const offset=base+(n&(count-1))*stride;
      words[offset]=q.context;
      words[offset+1]=q.object;
      words[offset+2]=q.param;
      words[offset+3]=q.option;
      words.set(new Int32Array(q.bytes.buffer,q.bytes.byteOffset,3),offset+4);
      if (q.option && !new Float32Array(words.buffer,(offset+4)*4,3).every(Number.isFinite)) return false;
      if (timed) words[offset+7]=tick();
      if (Atomics.compareExchange(words,write,n,n+1)!==n) return false;
      if (timed) Atomics.add(words,5,1);
      if (!Atomics.exchange(words,notified,1)) {
        port.postMessage(null);
        if (timed) Atomics.add(words,6,1);
      }
      return true;
    } finally {
      Atomics.store(words,writer,0);
    }
  }
  function drain(apply,wake=false) {
    if (wake) Atomics.store(words,notified,0);
    let at=Atomics.load(words,read);
    const end=Atomics.load(words,write)&mask;
    if (at===end) return;
    const start=timed && tick();
    if (timed) Atomics.add(words,7,1);
    for (;at!==end;at=(at+1)&mask) {
      const i=base+(at&(count-1))*stride;
      if (timed) {
        // Timer precision differs across realms. Clamp sub-quantum
        // skew after taking the signed difference across a counter wrap.
        const delay=Math.max(0,(tick()-words[i+7])|0);
        Atomics.add(words,8,delay);
        if (delay>(words[9]>>>0)) Atomics.store(words,9,delay);
      }
      const type=words[i+3] ? Float32Array : Int32Array;
      apply(words[i]>>>0,words[i+1]>>>0,words[i+2],Array.from(new type(words.buffer,(i+4)*4,3)));
      if (timed) Atomics.add(words,11,1);
    }
    if (timed) Atomics.add(words,10,(tick()-start)>>>0);
    Atomics.store(words,read,end);
  }
  function stats() {
    const get=i=>Atomics.load(words,i)>>>0;
    return {submitted:get(5),completed:get(11),signals:get(6),batches:get(7),
      queueUs:get(8),maxUs:get(9),serviceUs:get(10)};
  }
  return {words,publish,drain,grant,revoke,stats};
}
