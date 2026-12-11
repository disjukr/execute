// Readers can execute Wine or guest instructions concurrently. A mapping writer
// waits for readers to finish or reach a point with no translated pointer in use.
class ProcessExecution {
  constructor(tid,timing) {
    this.tid = tid;
    this.timing = timing;
    this.mappingDepth = 0;
  }
  attach(core) {
    this.state = new Int32Array(core.memory.buffer,Number(core.mappingControl()),3);
    this.acquire();
  }
  acquire() {
    const state = this.state;
    for (;;) {
      const writers = Atomics.load(state,1);
      if (writers) { this.wait(1,writers); continue; }
      const readers = Atomics.load(state,0);
      if (readers < 0) { this.wait(0,readers); continue; }
      if (Atomics.compareExchange(state,0,readers,readers+1) === readers) break;
    }
    this.checkTermination();
  }
  wait(index,expected) {
    const active=this.timing?.pause();
    Atomics.wait(this.state,index,expected);
    if (active) this.timing.resume();
  }
  release() {
    if (Atomics.sub(this.state,0,1) === 1) Atomics.notify(this.state,0);
  }
  checkTermination() {
    const exiting = Atomics.load(this.state,2);
    if (exiting && exiting !== this.tid) {
      this.release();
      throw ProcessExecution.peerStopped;
    }
  }
  checkpoint() {
    this.checkTermination();
    if (Atomics.load(this.state,1)) {
      this.release();
      this.acquire();
    }
  }
  beginMapping() {
    if (this.mappingDepth++) return;
    const state = this.state;
    Atomics.add(state,1,1);
    this.release();
    for (;;) {
      const busy = Atomics.compareExchange(state,0,0,-1);
      if (!busy) break;
      this.wait(0,busy);
    }
    Atomics.sub(state,1,1);
    Atomics.notify(state,1);
  }
  endMapping() {
    if (--this.mappingDepth) return;
    Atomics.store(this.state,0,1);
    Atomics.notify(this.state,0);
    this.checkpoint();
  }
  static peerStopped = Symbol('peer terminated');
}
