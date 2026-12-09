import { Worker as NodeWorker, parentPort, workerData } from 'node:worker_threads';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { runInThisContext, constants } from 'node:vm';

// Fixture-only compatibility: actual Node server and process workers, no DOM/Chrome.
const directory=workerData.directory;
globalThis.postMessage=(message,transfer)=>parentPort.postMessage(message,transfer);
globalThis.importScripts=(...names)=>{
  for (const name of names) {
    const filename=resolve(directory,name);
    runInThisContext(readFileSync(filename,'utf8'),{
      filename:pathToFileURL(filename).href,
      importModuleDynamically:constants.USE_MAIN_CONTEXT_DEFAULT_LOADER,
    });
  }
};
globalThis.fetch=async name=>new Response(readFileSync(resolve(directory,name)),{
  headers:{'Content-Type':'application/wasm'},
});
globalThis.Worker=class {
  constructor(entry) {
    this.worker=new NodeWorker(new URL(import.meta.url),{workerData:{directory,entry}});
    this.worker.on('message',data=>this.onmessage?.({data}));
    this.worker.on('error',error=>this.onerror?.({message:error.message,preventDefault(){}}));
  }
  postMessage(data,transfer) {this.worker.postMessage(data,transfer);}
  terminate() {return this.worker.terminate();}
};
globalThis.onmessage=null;
importScripts(workerData.entry);
parentPort.on('message',data=>globalThis.onmessage?.({data}));
