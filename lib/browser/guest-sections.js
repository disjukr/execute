// A section can have multiple handles and outlive all of them through a
// mapped view. A process has its own Wasm memory. Only the broker holds
// views into more than one process, limited to the exact section frames.
export function createGuestSectionTable(nativeActivity) {
  const handles=new Map(), frames=new Map(), shared=new Set();
  // One bit per physical page in this process's 16 GiB Wasm memory.
  // No worker needs the backing buffer of a different process.
  const bitmap=new Uint32Array(new SharedArrayBuffer(512*1024)), pages=new Map();
  const nativePages=new Uint32Array(new SharedArrayBuffer(bitmap.byteLength));
  const storedPages=new Uint32Array(new SharedArrayBuffer(bitmap.byteLength));
  // The broker removes the handle immediately. The owner drops the
  // corresponding local reference under its own mapping writer lease.
  const retired=new Set(),pending=new Int32Array(new SharedArrayBuffer(4));

  function mark(part) {
    const first=part.words.byteOffset/4096;
    for (let p=first;p<first+part.words.byteLength/4096;p++) {
      part.pages.set(p,part);
      Atomics.or(part.bitmap,p>>>5,1<<(p&31));
    }
  }

  function mergeBytes(before,merged,value) {
    for (let shift=0;shift<32;shift+=8) {
      const mask=255<<shift;
      if (((value^before)&mask) && !((merged^before)&mask)) merged=(merged&~mask)|(value&mask);
    }
    return merged;
  }

  function publishWord(words,index,seen,merged) {
    // A store to an unrelated byte can make the word comparison fail.
    // Dropping the other bytes would make that stale copy look like a
    // fresh write on the next handoff. Retry only the unchanged bytes,
    // preserving racing stores and publishing the whole word atomically.
    while (seen!==merged) {
      const actual=Atomics.compareExchange(words,index,seen,merged);
      if (actual===seen) return;
      merged=mergeBytes(seen,actual,merged);
      seen=actual;
    }
  }

  // Frame buffers usually have just a producer and a consumer. Avoid
  // walking the copy set twice per changed pixel. Sample both words
  // before publishing and keep any store racing the comparison.
  function mergePair(image,words,peer,start,end) {
    for (let i=start;i<end;i++) {
      // Skip four unchanged pixels at once, within this page or view.
      while (i+4<=end && image[i]===words[i] && image[i+1]===words[i+1] &&
             image[i+2]===words[i+2] && image[i+3]===words[i+3]) i+=4;
      if (i===end) break;
      const before=image[i],current=words[i];
      if (current===before) continue;
      const value=peer[i];
      const merged=value===before || value===current ? current : mergeBytes(before,current,value);
      image[i]=merged;
      if (current!==merged) publishWord(words,i,current,merged);
      if (value!==merged) publishWord(peer,i,value,merged);
    }
  }

  function synchronize(object,start=0,end=object.size/4) {
    const {copies,image}=object;
    if (copies.size<2) return;
    if (copies.size===2) {
      // Preserve insertion order for conflicts, and let the second pass
      // pick up changes to the peer made during the first pass.
      const [a,b]=copies;
      mergePair(image,a.words,b.words,start,end);
      mergePair(image,b.words,a.words,start,end);
      return;
    }
    // At an IPC handoff, merge changed words relative to the last handoff.
    // Preserve disjoint byte writes in a word and never overwrite a write
    // made concurrently after we sampled a guest word.
    for (const part of copies) {
      const words=part.words;
      for (let i=start;i<end;i++) {
        const before=image[i],current=words[i];
        if (before===current) continue;
        let merged=current;
        for (const other of copies) {
          const value=other===part ? current : other.words[i];
          other.seen=value;
          if (value===before || value===current) continue;
          merged=mergeBytes(before,merged,value);
        }
        image[i]=merged;
        for (const other of copies)
          if (other.seen!==merged) publishWord(other.words,i,other.seen,merged);
      }
    }
  }

  function attach(object,bytes) {
    const part={object,shared,bitmap,nativePages,storedPages,pages,words:new Int32Array(bytes.buffer,bytes.byteOffset,bytes.length/4)};
    if (object.copies.size) {
      synchronize(object);
      if (object.copies.size===1) object.image=object.copies.values().next().value.words.slice();
      for (const other of object.copies) {
        other.shared.add(object);
        if (!object.transferred) mark(other);
      }
      object.transferred=true;
      shared.add(object);
    }
    if (object.transferred) mark(part);
    if (object.image) part.words.set(object.image);
    object.copies.add(part);
    frames.set(bytes.byteOffset,part);
    return object;
  }

  function detach(part) {
    const {object}=part;
    synchronize(object);
    object.copies.delete(part);
    frames.delete(part.words.byteOffset);
    if (object.transferred) {
      const first=part.words.byteOffset/4096;
      for (let p=first;p<first+part.words.byteLength/4096;p++) {
        pages.delete(p);
        Atomics.and(bitmap,p>>>5,~(1<<(p&31)));
        Atomics.and(nativePages,p>>>5,~(1<<(p&31)));
        Atomics.and(storedPages,p>>>5,~(1<<(p&31)));
      }
    }
    shared.delete(object);
    for (const other of object.copies) {
      if (object.copies.size===1) other.shared.delete(object);
      else if (other.shared===shared) shared.add(object);
    }
    // A duplicated or inherited handle may still be awaiting its first
    // map. Keep its bytes, never the source's now reusable allocation.
    if (!object.copies.size && object.transferred) object.image=part.words.slice();
  }

  return {
    handles,bitmap,nativePages,storedPages,pending,
    retire(handle) {
      const entry=handles.get(handle);
      if (!entry || (entry.flags&2)) return;
      handles.delete(handle);
      retired.add(handle);
      Atomics.store(pending,0,1);
    },
    reap() {
      const batch=[];
      for (const handle of retired) {
        retired.delete(handle);
        batch.push(handle);
        if (batch.length===4) break;
      }
      if (!retired.size) Atomics.store(pending,0,0);
      return batch;
    },
    publish(handle,bytes,access,protection,attributes,flags) {
      if (!bytes) return handles.delete(handle);
      if (retired.has(handle)) return;
      const part=frames.get(bytes.byteOffset);
      if (!handle) {
        if (part) detach(part);
        return;
      }
      const object=part?.object ?? attach({copies:new Set(),size:bytes.length},bytes);
      handles.set(handle,{object,access,protection,attributes,flags});
    },
    duplicate(handle,source,access,flags) {
      if (!source.object.transferred) for (const part of source.object.copies) mark(part);
      source.object.transferred=true;
      handles.set(handle,{...source,access,flags});
    },
    importFrames(source,bytes) {
      if (bytes.length!==source.object.size || frames.has(bytes.byteOffset)) return false;
      attach(source.object,bytes);
      return true;
    },
    synchronize() {
      // The CPU page walker commits stores at the end of each slice.
      // Until a native helper first touches a writable shared span, no
      // copy in this process group can have pending native stores. The
      // flag never resets, even when a writer exits during a handoff.
      if (nativeActivity && !Atomics.load(nativeActivity,0)) return;
      // Raw writable spans can outlive a call. A completed memcpy or
      // memset only needs a single comparison at the next handoff.
      for (const object of shared) for (const part of object.copies) {
        const first=part.words.byteOffset/4096,end=first+object.size/4096;
        for (let i=first>>>5;i*32<end;i++) {
          let bits=Atomics.load(part.nativePages,i);
          const stored=Atomics.load(part.storedPages,i);
          if (stored) {
            // Claim just this section's pages before comparing. A write
            // published during the comparison stays set for the next IPC.
            const lo=Math.max(0,first-i*32),hi=Math.min(32,end-i*32);
            const mask=stored & (-1<<lo) & (0xffffffff>>>(32-hi));
            if (mask) Atomics.and(part.storedPages,i,~mask);
            bits|=mask;
          }
          while (bits) {
            const page=i*32+31-Math.clz32(bits);
            bits&=~(1<<(page&31));
            if (page<first || page>=end) continue;
            const offset=(page-first)*1024;
            synchronize(object,offset,offset+1024);
          }
        }
      }
    },
    commit(writes) {
      for (const p of writes) {
        const part=pages.get(p);
        if (!part) continue;
        const start=p*1024-part.words.byteOffset/4;
        synchronize(part.object,start,start+1024);
      }
    },
    release() {
      for (const part of frames.values()) detach(part);
      handles.clear();
      retired.clear();
      Atomics.store(pending,0,0);
    },
  };
}
