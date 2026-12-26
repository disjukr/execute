// Readers can execute Wine or guest instructions concurrently. A mapping writer
// waits for readers to finish or reach a point with no translated pointer in use.
class ProcessExecution {
  constructor(tid,timing,suspended) {
    this.tid = tid;
    this.suspended = suspended;
    this.timing = timing;
    this.mappingDepth = 0;
  }
  attach(core) {
    this.state = new Int32Array(core.memory.buffer,Number(core.mappingControl()),3);
    this.acquire();
  }
  // Called with a reader held. A CPU may briefly change the reader
  // count from 1 to -2. The first waiter changes -2 to -3 before
  // sleeping. Both CPU states exclude new readers like a writer (-1).
  // Only the owner has a live release function. Cancelling any other CPU
  // or cancelling a completed chain leaves the reader count untouched.
  bindCpuLease(use,release) {
    (this.cpuLeases ??= []).push(release);
    use(BigInt(this.state.byteOffset),1);
  }
  releaseCpuLease() {
    if (this.cpuLeases) for (const release of this.cpuLeases) release();
  }
  acquire() {
    const state = this.state;
    for (;;) {
      const writers = Atomics.load(state,1);
      if (writers) { this.wait(1,writers); continue; }
      const readers = Atomics.load(state,0);
      if (readers < 0) { this.wait(0,readers); continue; }
      if (Atomics.compareExchange(state,0,readers,readers+1) !== readers) continue;
      this.checkTermination();
      // Test under the read lease so a context reader taking the write
      // lease cannot miss us. Never park with a mapped pointer in use.
      if (!this.suspended || !Atomics.load(this.suspended,0)) return;
      this.release();
      this.wait(0,1,this.suspended);
    }
  }
  wait(index,expected,state=this.state) {
    // Announce only a wait for an exclusive CPU. The owner exchanges
    // either state for 1 on release and wakes all waiters on -3.
    // If it has already left, wait's value check prevents a lost wake.
    if (state===this.state && !index && expected===-2) {
      Atomics.compareExchange(state,0,-2,-3);
      expected=-3;
    }
    const active=this.timing?.pause();
    const waitStart=this.timing?.waits?.start();
    Atomics.wait(state,index,expected);
    this.timing?.waits?.end(state===this.state ? 'mapping' : 'suspension',waitStart);
    if (active) this.timing.resume();
  }
  release() {
    if (this.cpuLeases && Atomics.load(this.state,0) <= -2) this.releaseCpuLease();
    // Only a pending writer sleeps on a positive reader count. Its
    // registration precedes the first attempt to claim an empty set.
    if (Atomics.sub(this.state,0,1) === 1 && Atomics.load(this.state,1)) Atomics.notify(this.state,0);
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
    if (!this.mappingDepth && (Atomics.load(this.state,1) ||
        (this.suspended && Atomics.load(this.suspended,0)))) {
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
