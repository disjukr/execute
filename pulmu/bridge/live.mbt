// SPDX-License-Identifier: MIT

///|
/// Trace-only storage never retains an executable function or page after
/// invalidation. Keep successive translations at the same PC distinct.
priv struct Sample {
  mut calls : UInt64
  mut retired : UInt64
  mut longest : UInt64
  mut misses : UInt64
  mut short : UInt64
}

///|
/// Charge actual retired instructions inside a chain. An entry can
/// request promotion only once, even when a loop never returns to JS.
priv struct Entry {
  code : FuncRef[(UInt64, UInt64, UInt64, UInt64, UInt64) -> UInt64]
  mut remaining : UInt64
  tier : Int32
  sample : Sample?
}

///|
/// Separate the live CPU and its decoded pages from the flat reference CPU.
/// Changing compiler input must never replace a guest's architectural state.
priv struct Page {
  mut image : @ir.Image?
  visits : Map[UInt64, Int32]
  entries : Map[UInt64, Entry]
  mut epoch : UInt64
  mut interpreted : Bool
}

///|
priv struct Live {
  cpu : @interpreter.Cpu
  bus : @interpreter.Bus
  pages : Map[UInt64, Page]
  ready : Array[UInt64]
  counters : FixedArray[UInt64]?
  records : Array[Sample]
}

///|
let live : Ref[Live?] = Ref(None)

///|
#export_name("adapter")
pub fn adapter(maximum : UInt64) -> Int32 {
  product.bytes = @wasm.adapter(maximum)
  product.bytes.length()
}

///|
/// Native function references are typed Wasm references on the GC backend.
/// The portable compiler and interpreter stay usable on other targets.
#export_name("connect")
pub fn connect(
  frame : UInt64,
  shared : Bool,
  page : FuncRef[(UInt64, Int32) -> UInt64],
  load : FuncRef[(UInt64, Int32) -> UInt64],
  store : FuncRef[(UInt64, Int32, UInt64) -> UInt64],
  sync : FuncRef[(UInt64, Int32) -> UInt64],
  trace : Bool,
) -> Unit {
  let bus : @interpreter.Bus = { frame, shared, page, load, store, sync, }
  let cpu = @interpreter.Cpu::new(0UL, 0, bus=Some(bus))
  live.val = Some({
    cpu,
    bus,
    pages: Map([]),
    ready: [],
    records: [],
    counters: if trace {
      Some(FixedArray::make(4, 0UL))
    } else {
      None
    },
  })
}

///|
/// The worker can acquire a different process CPU between slices. Only
/// frame storage changes. Decoded and compiled code uses the same space.
#export_name("bindFrame")
pub fn bind_frame(frame : UInt64) -> Unit {
  if live.val is Some(l) {
    l.bus.frame = frame
  }
}

///|
#export_name("keepPage")
pub fn keep_page(epoch : UInt64) -> Unit {
  if live.val is Some(l) {
    if l.pages.get(session.image.base) is Some(page) {
      page.image = Some(session.image)
    } else {
      l.pages[session.image.base] = {
        image: Some(session.image),
        visits: Map([]),
        entries: Map([]),
        interpreted: false,
        epoch,
      }
    }
  }
}

///|
#export_name("dropPage")
pub fn drop_page(base : UInt64) -> Unit {
  if live.val is Some(l) {
    l.pages.remove(base)
  }
}

///|
#export_name("clearPages")
pub fn clear_pages() -> Unit {
  if live.val is Some(l) {
    l.pages.clear()
    l.ready.clear()
  }
}

///|
/// A parked thread can reconstruct decoded images from its immutable
/// snapshots. Keep counters and typed links so wakeups do not have to
/// warm or compile them again. No guest memory or callbacks are used.
#export_name("park")
pub fn park() -> Int32 {
  let mut released = 0
  if live.val is Some(l) {
    for _, page in l.pages {
      if page.image is Some(_) {
        page.image = None
        released += 1
      }
    }
    session.image = @ir.Image::new(b"", 0UL)
    session.code = []
    product.bytes = b""
  }
  released
}

///|
/// Age only disposable interpreter graphs. The original instruction
/// bytes, counts, current generation and compiled entries survive.
#export_name("trimCold")
pub fn trim_cold() -> Unit {
  if live.val is Some(l) {
    for _, page in l.pages {
      if page.interpreted {
        page.interpreted = false
      } else if page.image is Some(image) && image.cached() > 0 {
        image.clear_steps()
      }
    }
  }
}

///|
#export_name("selectPage")
pub fn select_page(base : UInt64) -> Bool {
  guard live.val is Some(l) else { return false }
  guard l.pages.get(base) is Some(page) else { return false }
  guard page.image is Some(image) else { return false }
  session.image = image
  true
}

///|
/// Only the next synchronous compile may use this page's observations.
#export_name("observeBranches")
pub fn observe_branches() -> Unit {
  if live.val is Some(l) && l.pages.get(session.image.base) is Some(page) {
    product.observed = Some(page.visits)
  }
}

///|
#export_name("markJit")
pub fn mark_jit(
  base : UInt64,
  pc : UInt64,
  run : FuncRef[(UInt64, UInt64, UInt64, UInt64, UInt64) -> UInt64],
  remaining : UInt64,
  tier : Int32,
) -> Unit {
  if live.val is Some(l) && l.pages.get(base) is Some(page) {
    page.visits[pc] = -1
    let sample = if l.counters is Some(_) {
      let s : Sample = {
        calls: 0UL,
        retired: 0UL,
        longest: 0UL,
        misses: 0UL,
        short: 0UL,
      }
      l.records.push(s)
      Some(s)
    } else {
      None
    }
    page.entries[pc] = { code: run, remaining, tier, sample, }
  }
}

///|
/// Calls, retired baseline instructions, optimized instructions and AOT.
#export_name("jitCounter")
pub fn jit_counter(slot : Int32) -> UInt64 {
  guard live.val is Some(l) && l.counters is Some(c) else { return 0UL }
  c[slot]
}

///|
#export_name("jitMetric")
pub fn jit_metric(index : Int32, slot : Int32) -> UInt64 {
  guard live.val is Some(l) else { return 0UL }
  let s = l.records[index]
  match slot {
    0 => s.calls
    1 => s.retired
    3 => s.misses
    4 => s.short
    _ => s.longest
  }
}

///|
#export_name("hotCount")
pub fn hot_count() -> Int32 {
  guard live.val is Some(l) else { return 0 }
  l.ready.length()
}

///|
/// Diagnostics are queried outside the execution path and never visit
/// the contents of any guest mapping.
#export_name("resident")
pub fn resident(kind : Int32) -> Int32 {
  guard live.val is Some(l) else { return 0 }
  let mut count = 0
  for _, page in l.pages {
    match kind {
      0 => if page.image is Some(_) { count += 1 }
      1 => if page.image is Some(image) { count += image.cached() }
      2 => count += page.visits.length()
      _ => count += page.entries.length()
    }
  }
  count
}

///|
#export_name("takeHot")
pub fn take_hot() -> UInt64 {
  guard live.val is Some(l) else { abort("CPU not connected") }
  l.ready.pop().unwrap()
}

///|
#export_name("runPage")
pub fn run_page(budget : UInt64, threshold : Int32) -> UInt64 {
  guard live.val is Some(l) else { abort("interpreter not bound") }
  let page = l.pages[session.image.base]
  page.interpreted = true
  l.cpu.restore(l.bus)
  let n = if threshold < 0 {
    // A short slice finishes inside the current fragment (-1). For an
    // independent entry guard failure (-2) stop at the next branch, so
    // an unrelated hot loop on the same page can re-enter compiled code.
    l.cpu.run(session.image, budget, one_block=threshold == -2)
  } else {
    l.cpu.run(session.image, budget, visits=Some(page.visits), threshold~)
  }
  let stop = l.cpu.stop
  l.cpu.save(l.bus, reason(stop), fault_address(stop))
  n
}

///|
#export_name("validatePage")
pub fn validate_page(base : UInt64, epoch : UInt64) -> Unit {
  if live.val is Some(l) && l.pages.get(base) is Some(page) {
    page.epoch = epoch
  }
}

///|
/// Execute links between separately compiled modules with one typed
/// Wasm call per edge. The stack stays bounded even on indirect cycles.
/// A fetch can only hit after this exact page was checked for the current
/// mapping generation. Faults and stale links return the committed frame.
#export_name("runChain")
pub fn run_chain(
  budget : UInt64,
  epoch : UInt64,
  version : FuncRef[() -> UInt64],
  base : UInt64,
  start : UInt64,
) -> UInt64 {
  guard live.val is Some(l) else { abort("CPU not connected") }
  let bus = l.bus
  let frame = bus.frame
  let mut retired = 0UL
  let mut origin = base
  let mut pc = start
  let mut entry = l.pages[origin].entries[pc]
  while true {
    let n = (entry.code)(frame, origin, 0UL, 0UL, budget - retired)
    if l.counters is Some(c) {
      c[0] += 1UL
      c[entry.tier] += n
      if entry.sample is Some(s) {
        s.calls += 1UL
        s.retired += n
        match (bus.load)(frame + (@ir.SLOTS * 8).to_uint64(), 8) {
          24UL => s.short += 1UL
          25UL => s.misses += 1UL
          _ => ()
        }
        if n > s.longest {
          s.longest = n
        }
      }
    }
    if entry.remaining != 0UL {
      if n >= entry.remaining {
        entry.remaining = 0UL
        l.ready.push(pc)
      } else {
        entry.remaining -= n
      }
    }
    retired += n
    if n == 0UL ||
      retired >= budget ||
      (bus.load)(frame + (@ir.SLOTS * 8).to_uint64(), 8) != 1UL ||
      version() != epoch {
      break
    }
    pc = (bus.load)(frame + (@ir.PC * 8).to_uint64(), 8)
    origin = pc & 0xfffffffffffff000UL
    guard l.pages.get(origin) is Some(page) && page.epoch == epoch else {
      break
    }
    guard page.entries.get(pc) is Some(target) else { break }
    entry = target
  }
  retired
}
