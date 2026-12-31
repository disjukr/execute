// SPDX-License-Identifier: MIT
// Local startup experiment. No package, installed game, browser profile or
// live compiler is modified. The private packs contain guest code. Only use
// trusted training output, just like a runtime built from a local checkout.
import {createHash,randomUUID} from "node:crypto";
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {gzipSync} from "node:zlib";
import {encodePulmuPack} from "../pulmu/tier3/pack/encode.mjs";
import {preparePulmuEntry} from "../pulmu/runtime/js/optimize.mjs";

export const studyModes=["learn","reuse-profile","reuse-tier1","reuse-tier2"];
const digest=bytes=>createHash("sha256").update(bytes).digest("hex");

// The ordinary scheduler allows a same-window baseline to satisfy a
// different request if its public labels cover all requested entries.
// Keep region layouts and optimization decisions separate. The actual
// bytes are always compared, even on a perfect key match.
export function reuseKeys(m) {
  const prefix=[m.tier,+m.longMode,+m.shared,String(m.maximum),+!!m.atomicEpoch];
  const keys=[JSON.stringify([...prefix,"exact",m.key])];
  if (m.tier==="tier1" && !m.windows && m.coverage)
    keys.push(JSON.stringify([...prefix,"coverage",m.coverage]));
  return keys;
}

function publishTraining(channel,m,r) {
  if (!r.wasm || typeof m.tier!=="string" || !r.module || !r.starts?.length || !m.entries?.length || !m.key) return;
  const row={tier:m.tier,keys:reuseKeys(m),wide:!!m.windows,starts:Array.from(r.starts,String),
    compileMs:r.compileMs,source:m.bytes,wasm:r.wasm};
  postMessage({kind:channel,row});
}

// Use a pre-existing test page, never a writable HTTP endpoint. Cut off
// collection at the first useful scene. CDP drains it after the game test.
function collect(channel,detailed) {
  if (window.top!==window || location.protocol!=="http:") return;
  let ended=false;
  const rows=[],events=[];
  window.Worker=class extends Worker {
    constructor(...args) {
      super(...args);
      if (!new URL(args[0],document.baseURI).pathname.endsWith("/server-worker.js")) return;
      this.addEventListener("message",e=>{
        const data=e.data;
        if (data?.kind!==channel) return;
        e.stopImmediatePropagation();
        if (ended) return;
        if (data.row) rows.push(data.row);
        if (data.event) events.push(data.event);
      },true);
    }
  };
  window[channel]=async action=>{
    if (action==="read") {
      const batch=[];
      for (let size=0;rows.length && size<512*1024;) {
        const {source,wasm,...rest}=rows.shift();
        batch.push({...rest,source:source.toBase64(),wasm:wasm.toBase64()});
        size+=source.length+wasm.length;
      }
      return batch;
    }
    if (ended) throw Error("Duplicate startup boundary");
    ended=true;
    const sample={timeOrigin:performance.timeOrigin,end:performance.now(),events,count:rows.length};
    if (detailed && globalThis.pulmuSnapshot) {
      const {stats,threads}=pulmuSnapshot();
      Object.assign(sample,{stats,threads});
    }
    if (action==="learn") {
      const db=await new Promise((resolve,reject)=>{
        const request=indexedDB.open("execute-pulmu-pages");
        request.onupgradeneeded=()=>request.transaction.abort();
        request.onerror=()=>reject(request.error);
        request.onsuccess=()=>resolve(request.result);
      });
      try {
        const store=db.transaction("profiles").objectStore("profiles");
        const read=req=>new Promise((resolve,reject)=>{
          req.onsuccess=()=>resolve(req.result);
          req.onerror=()=>reject(req.error);
        });
        const [keys,records]=await Promise.all([read(store.getAllKeys()),read(store.getAll())]);
        sample.profiles=keys.map(([scope],i)=>[scope,records[i]]);
      } finally { db.close(); }
    }
    return sample;
  };
}

// Shard in completion order to keep neighboring startup requests together.
// Every shard is a normal PLM4 primary pack. A slot is an opaque ordinal,
// not a guest RVA. This lets multi-page translations keep their full input.
export function encodeStudy(profiles,rows,identity,limit=512*1024) {
  if (!profiles?.length) throw Error("No file-backed profile at startup");
  const assets=new Map(),summary={},indexes={};
  function asset(name,bytes) {
    name="pulmu-study-"+name+".bin";
    assets.set(name,bytes);
    return {name,sha256:digest(bytes),compressed:bytes.length};
  }
  function index(name,obj) {
    const raw=Buffer.from(JSON.stringify(obj));
    indexes[name]={...asset(name,gzipSync(raw)),size:raw.length};
  }
  index("profile",profiles);
  summary.profile={records:profiles.length};
  let slot=0;
  for (const tier of ["tier1","tier2"]) {
    const files=[],images={},routes=[],seen=new Set();
    let entries=[],size=0,wasmBytes=0,compileMs=0;
    function flush() {
      if (!entries.length) return;
      const pack=encodePulmuPack([{key:tier,entries}]);
      const i=files.length;
      const {name,compressed}=asset(tier+"-"+i,pack.data);
      files.push({name,compressed,size:pack.size,digest:pack.digest});
      for (const {start,end,first,count} of pack.ranges)
        (images[tier]??=[]).push([start,end,i,first,count]);
      entries=[]; size=0;
    }
    for (const row of rows) {
      if (row.tier!==tier) continue;
      const source=Buffer.from(row.source,"base64"),wasm=Buffer.from(row.wasm,"base64");
      const id=JSON.stringify([row.keys[0],digest(source)]);
      if (seen.has(id)) continue;
      if (!source.length || !row.starts?.length || !row.starts.every(n=>Number.isSafeInteger(Number(n))) ||
          !WebAssembly.validate(wasm) || !(row.compileMs>=0)) throw Error("Invalid training body");
      if (size>=limit) flush();
      seen.add(id);
      entries.push({fn:{rva:++slot,span:1,preferred:true},source,body:{wasm},foldedLoops:0,unrolledLoops:0});
      routes.push({slot,keys:row.keys,wide:row.wide,starts:row.starts,compileMs:row.compileMs,bytes:wasm.length});
      wasmBytes+=wasm.length;
      compileMs+=row.compileMs;
      size+=source.length+wasm.length;
    }
    flush();
    if (!routes.length) throw Error("No successful training code for "+tier);
    index(tier,{files,images,routes});
    summary[tier]={records:routes.length,wasmBytes,compileMs,shards:files.length,
      compressed:files.reduce((n,file)=>n+file.compressed,0)};
  }
  return {manifest:{version:1,identity,indexes,summary,
    files:[...assets].map(([name,data])=>[name,digest(data)])},assets};
}

export function saveStudy(dir,{manifest,assets}) {
  mkdirSync(dir,{mode:0o700});
  const put=(name,data)=>writeFileSync(join(dir,name),data,{flag:"wx",mode:0o600});
  for (const [name,bytes] of assets) put(name,bytes);
  put("manifest.json",JSON.stringify(manifest,null,2)+"\n");
}

export function loadStudy(dir,identity,level) {
  const raw=readFileSync(join(dir,"manifest.json"));
  const m=JSON.parse(raw);
  if (m.version!==1 || m.identity!==identity || !["profile","tier1","tier2"].includes(level))
    throw Error("Use training data from this exact game, runtime and policy");
  const assets=new Map(),indexes={};
  for (const tier of ["profile","tier1","tier2"]) {
    indexes[tier]=m.indexes[tier];
    for (const [name,hash] of m.files) {
      if (!/^pulmu-study-(profile|tier[12])(-\d+)?\.bin$/.test(name)) throw Error("Invalid study file");
      if (!name.startsWith("pulmu-study-"+tier)) continue;
      const data=readFileSync(join(dir,name));
      if (digest(data)!==hash) throw Error("Changed study file "+name);
      assets.set(name,data);
    }
    const index=indexes[tier];
    if (index?.name!=="pulmu-study-"+tier+".bin" || !assets.has(index.name) ||
        digest(assets.get(index.name))!==index.sha256) throw Error("Missing study index");
    if (tier===level) break;
  }
  return {assets,indexes,summary:m.summary,seed:digest(raw)};
}

// Inlined into the private benchmark server worker. The pool still
// decides priority, concurrency, cancellation, joining and publication.
// A miss goes back to the original compiler with the original request.
export function createStudy(indexes,makePacks,same,keysFor,prepare,report,detailed,request=fetch) {
  const now=()=>performance.now();
  const stamp=()=>performance.timeOrigin+now();
  const loading=new Map(),first=new Set();
  function event(type,tier,fields) {
    if (!detailed && first.has(type+tier)) return;
    first.add(type+tier);
    report({type,tier,at:stamp(),...fields});
  }
  event("enabled","profile",{levels:Object.keys(indexes)});
  async function read(tier) {
    const {name,sha256,size}=indexes[tier];
    const start=now(),response=await request(name);
    if (!response.ok) throw Error("Study index unavailable");
    const compressed=await response.arrayBuffer();
    const read=now();
    const hash=new Uint8Array(await crypto.subtle.digest("SHA-256",compressed));
    if (hash.toHex()!==sha256) throw Error("Study index changed");
    const checked=now();
    const stream=new Response(compressed).body.pipeThrough(new DecompressionStream("gzip"));
    const buffer=await new Response(stream).arrayBuffer();
    if (buffer.byteLength!==size) throw Error("Study index size mismatch");
    const unpacked=now();
    const data=JSON.parse(new TextDecoder().decode(buffer));
    const map=new Map();
    if (tier==="profile") {
      for (const [scope,row] of data) {
        if (!map.has(scope)) map.set(scope,[]);
        map.get(scope).push(row);
      }
    } else {
      for (const row of data.routes) {
        row.starts=row.starts.map(row.wide ? BigInt : Number);
        for (const key of row.keys) {
          if (!map.has(key)) map.set(key,[]);
          map.get(key).push(row);
        }
      }
    }
    event("index",tier,{readMs:read-start,checkMs:checked-read,inflateMs:unpacked-checked,parseMs:now()-unpacked,
      size,compressed:compressed.byteLength});
    return {map,packs:tier!=="profile" && makePacks(data,request,info=>event("pack",tier,info))};
  }
  function index(tier) {
    if (!loading.has(tier)) loading.set(tier,read(tier).catch(error=>{
      event("error",tier,{message:String(error)});
    }));
    return loading.get(tier);
  }
  async function restore(m) {
    const tier=m.tier;
    if (!indexes[tier] || !m.key || !m.entries?.length) return;
    const start=now();
    const table=await index(tier);
    if (!table) return;
    const tried=new Set();
    for (const key of keysFor(m)) for (const row of table.map.get(key)??[]) {
      if (tried.has(row) || row.wide!==!!m.windows || !m.entries.every(pc=>row.starts.includes(pc))) continue;
      tried.add(row);
      const item=await table.packs.find(tier,row.slot);
      if (!item || item.wasmBytes!==row.bytes) {
        event("error",tier,{message:"Invalid pack",slot:row.slot});
        continue;
      }
      const check=now();
      if (!same(m.bytes,item.source)) continue;
      const begin=now();
      const module=await item.compile();
      const ready=now();
      if (tier==="tier1") prepare(module);
      const end=now(),browserMs=end-begin,lookupMs=begin-start;
      event("hit",tier,{slot:row.slot,bytes:row.bytes,lookupMs,matchMs:begin-check,
        compileMs:ready-begin,prepareMs:end-ready,savedWorkMs:row.compileMs});
      return {module,starts:row.starts,tier:tier==="tier1"?1:2,deopt:true,cache:"disk",elapsed:browserMs,
        // Use the training cost as the promotion forecast, as in restorePulmuPage.
        compileMs:row.compileMs,wasmBytes:row.bytes,...(detailed && {metrics:{
          lookupMs,browserMs,entrySetupMs:end-ready,wasmBytes:row.bytes,timings:{}}})};
    }
  }
  return {
    async profiles(scope) {
      const rows=(await index("profile"))?.map.get(scope)??[];
      if (rows.length) event("profile","profile",{records:rows.length});
      return rows;
    },
    submit(m,receive,compile) {
      if (!indexes[m.tier]) return compile(m);
      m={...m,bytes:new Uint8Array(m.bytes)};
      restore(m).catch(error=>event("error",m.tier,{message:String(error)})).then(result=>{
        if (result) receive(result);
        else compile(m);
      });
    },
  };
}

// Diagnostic builds only. Mark restored modules with a private custom
// section so copies across workers and joined subscribers can be counted
// once. The hot path in the timed run gets exactly the training bytes.
export function markStudy(bytes,slot) {
  const tagged=new Uint8Array(bytes.length+12);
  tagged.set(bytes);
  tagged.set([0,10,5,115,116,117,100,121],bytes.length);
  new DataView(tagged.buffer).setUint32(bytes.length+8,slot,true);
  return tagged;
}

function rememberStudy(usage,body) {
  if (!body?.study) return;
  const {slot,installedAt,firstAt}=body.study;
  (usage.reuse??=[]).push({slot,installedAt,firstAt,bytes:body.bytes});
}

function edit(engine,file,edits,extra="") {
  let script=(engine.override.get(file)??readFileSync(join(engine.root,"assets",file))).toString();
  for (const [from,to] of edits) {
    if (script.split(from).length!==2) throw Error("Rebuild the Pulmu test runtime before editing "+file+" at "+from);
    script=script.replace(from,()=>to);
  }
  engine.override.set(file,Buffer.from(script+"\n"+extra));
}

function setupTraining(engine,id) {
  edit(engine,"pulmu-compiler-worker.js",[["delete result.wasm;","// Training keeps the emitted module through submission."]]);
  const at="function complete(job, result) {";
  edit(engine,"server-worker.js",[[at,at+"\n    if (job.listeners.size) publishTraining("+id+",job.message,result);\n    delete result.wasm;"]],
    reuseKeys+"\n"+publishTraining);
}

function setupReuse(engine,id,indexes,detailed) {
  const route="function submitCompile(slot, message, receive) {";
  const edits=[
    ["if (result && !result.cache) remember(coverage,bytes,result);",
      'if (result && (!result.cache || result.cache==="disk")) remember(coverage,bytes,result);'],
    ["cache.profiles?.(scope)??[]","study.profiles(scope)"],
    [route,route+"\n    return study.submit(message,receive,input=>submitFresh(slot,input,receive));\n  }\n  function submitFresh(slot,message,receive) {"],
  ];
  if (detailed) {
    edits.push(
      ["if (!compressed || (chunk && compressed.byteLength","const read=onLoad && performance.now();\n    if (!compressed || (chunk && compressed.byteLength"],
      ['const stream = new Response(compressed).body.pipeThrough(new DecompressionStream("gzip"));',
        'const checkedAt=onLoad && performance.now();\n    const stream = new Response(compressed).body.pipeThrough(new DecompressionStream("gzip"));'],
      ["compressed:received,size,elapsed:performance.now()-start","compressed:received,size,elapsed:performance.now()-start,"+
        "readMs:read-start,checkMs:checkedAt-read,inflateMs:performance.now()-checkedAt"],
      ["WebAssembly.compile(new Uint8Array(buffer,pos+span,length))","WebAssembly.compile(markStudy(new Uint8Array(buffer,pos+span,length),start))"],
    );
    edit(engine,"run.js",[
      ["const run = j ?? f;",'const run = j ?? f;\n      const tag=WebAssembly.Module.customSections(module,"study")[0];\n'+
        "      if (tag?.byteLength===4) studySlots.set(run,new DataView(tag).getUint32(0,true));"],
      ["this.#bodies.set(run, body);","this.#bodies.set(run, body);\n        if (studySlots.has(run)) body.study={slot:studySlots.get(run),installedAt:performance.timeOrigin+performance.now()};"],
      ["if (body?.job && retired) {","if (body?.study && retired) {\n"+
        "        const first=performance.timeOrigin+Number(unsigned(this.#engine.jitMetric(i, 8)))/1e6;\n"+
        "        body.study.firstAt=Math.min(body.study.firstAt??Infinity,first);\n      }\n      if (body?.job && retired) {"],
      ["for (const body of all) recordBaselineUse(usage, body);",
        "for (const body of all) { recordBaselineUse(usage, body); rememberStudy(usage,body); }"],
    ],"const studySlots=new WeakMap();\n"+rememberStudy);
  }
  edit(engine,"server-worker.js",edits,
    "let pulmuPreparationImports;\n"+preparePulmuEntry+"\n"+reuseKeys+"\n"+(detailed?markStudy+"\n":"")+
    "const study=("+createStudy+")("+JSON.stringify(indexes)+",createPulmuPacks,samePulmuPage,reuseKeys,preparePulmuEntry,"+
    "event=>postMessage({kind:"+id+",event}),"+detailed+");");
}

export function configureStudy(engine,game,{input,from,detailed,repeat=1}) {
  const mode=engine?.config.mode;
  if (!studyModes.includes(mode)) return;
  const learning=mode==="learn";
  if (repeat!==1 || !input || (learning ? from||!detailed : !from))
    throw Error("Use learn once with --trace-pulmu, then --reuse-from DIR in fresh browsers");
  const identity=digest([game,input,engine.trainingSha256,
    digest(readFileSync(join(engine.root,"assets","pe.js")))].join("/"));
  const id=JSON.stringify(randomUUID());
  // The harness and frozen seed live across rounds. Browser state
  // belongs to one CDP connection and is consumed exactly once.
  const launches=new WeakMap(),origins=new Set();
  let data;
  if (learning) setupTraining(engine,id);
  else {
    data=loadStudy(from,identity,mode.slice(6));
    engine.config.seed=data.seed;
    setupReuse(engine,id,data.indexes,detailed);
  }
  // Keep the runtime identity common to all arms. Hash the actual
  // measurement hooks separately so --resume cannot mix revisions.
  const harness=createHash("sha256");
  for (const [name,bytes] of engine.override)
    harness.update(name).update(bytes.toString().replaceAll(id,"<channel>"));
  engine.config.studySha256=harness.update(String(collect)).update(String(configureStudy)).digest("hex");
  async function evaluate(call,action) {
    const {result,exceptionDetails}=await call("Runtime.evaluate",{
      expression:"window["+id+"]("+JSON.stringify(action)+")",awaitPromise:true,returnByValue:true,
    });
    if (exceptionDetails) throw Error(exceptionDetails.exception?.description??exceptionDetails.text);
    return result.value;
  }
  return {
    assets:data?.assets,
    install(call) {
      launches.set(call,{});
      return call("Page.addScriptToEvaluateOnNewDocument",{source:"("+collect+")("+id+","+detailed+")"});
    },
    async stage(call,stage) {
      const launch=launches.get(call);
      if (!launch) throw Error("Missing startup installation");
      if (launch.sample || stage!==(game==="tm"?"drive":"board")) return;
      const sample=await evaluate(call,mode);
      if (!Number.isFinite(sample.timeOrigin)) throw Error("Missing startup origin");
      if (origins.has(sample.timeOrigin)) throw Error("Duplicate startup origin");
      origins.add(sample.timeOrigin);
      launch.sample=sample;
    },
    async save(call,out) {
      const sample=launches.get(call)?.sample;
      if (!sample) throw Error("Missing startup boundary");
      launches.delete(call);
      const {profiles,...receipt}=sample;
      if (learning) {
        const rows=[];
        while (rows.length<sample.count) {
          const next=await evaluate(call,"read");
          if (!next?.length) throw Error("Missing training record");
          rows.push(...next);
        }
        const start=performance.now();
        const pack=encodeStudy(profiles,rows,identity);
        saveStudy(join(out,"reuse"),pack);
        receipt.packMs=performance.now()-start;
        receipt.summary=pack.manifest.summary;
      } else {
        const {events}=sample;
        // A valid request stream may have no matching Tier 2 code. Keep
        // those cold outcomes to avoid selecting only successful hits.
        const enabled=events.find(e=>e.type==="enabled");
        const error=events.find(e=>e.type==="error" || !Object.hasOwn(data.indexes,e.tier));
        if (error || !events.some(e=>e.type==="profile") ||
            enabled?.levels.join()!==Object.keys(data.indexes).join())
          throw Error("Unverified startup reuse "+JSON.stringify(error??events.slice(0,6)));
        receipt.seed=data.seed;
        receipt.summary=data.summary;
      }
      writeFileSync(join(out,"reuse.json"),JSON.stringify({mode,identity,...receipt})+"\n",{flag:"wx",mode:0o600});
    },
  };
}
