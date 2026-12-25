// SPDX-License-Identifier: MIT

///|
/// Paged entry ABI, shared by all execution tiers. The fourth argument
/// is private to the installed entry. A caller may always use zero for
/// ordinary PC dispatch. Only committed instructions contribute to the
/// returned count. PC, stop and fault remain in the Memory64 frame.
pub type FrameEntry = FuncRef[
  (UInt64, UInt64, UInt64, UInt64, UInt64) -> UInt64,
]

///|
/// Trace-only storage never retains an executable function or page after
/// invalidation. Keep successive translations at the same PC distinct.
priv struct Sample {
  mut calls : UInt64
  mut retired : UInt64
  mut longest : UInt64
  mut misses : UInt64
  mut short : UInt64
  mut samples : UInt64
  mut ns : UInt64
  mut measured : UInt64
}

///|
/// Charge actual retired instructions inside a chain. An entry can
/// request promotion only once, even when a loop never returns to JS.
priv struct Entry {
  origin : UInt64
  arg : UInt64
  preserved : Int32
  code : FrameEntry
  mut remaining : UInt64
  mut samples_left : Int32
  mut candidate : UInt64
  mut stable : UInt64?
  tier : Int32
  sample : Sample?
  mut trial : Trial?
}

///|
/// Unprofiled AOT entries in the same module share a single function.
/// A bit belongs to exactly one instruction start on this 4 KiB page.
/// A generic repair can remove that bit and override just one entry.
priv struct Packed {
  bits : FixedArray[UInt64]
  target : Entry
  mut size : Int32
}

///|
/// Separate the live CPU and its decoded pages from the flat reference CPU.
/// Changing compiler input must never replace a guest's architectural state.
priv struct Page {
  mut image : @ir.Image?
  mut warm : @interpreter.WarmPage?
  visits : Map[UInt64, Ref[Int32]]
  entries : Map[UInt64, Entry]
  mut packed : Packed?
  mut epoch : UInt64
  mut linked_epoch : UInt64
  // Only a successful check of this page and all borrowed snapshots
  // can certify private immutable code. Zero disables reuse.
  mut immutable_at : UInt64
  mut interpreted : Bool
  mut exit_pc : UInt64
  mut has_exit : Bool
  mut dependencies : Bool
  borrowed : Array[UInt64]
}

///|
/// A direct-mapped cache for dynamic jumps between separately compiled
/// regions. The full PC and generation determine a hit. The index is
/// only a hint and a miss always consults the complete page table.
priv struct Link {
  mut origin : UInt64
  mut arg : UInt64
  mut preserved : Int32
  mut pc : UInt64
  mut epoch : UInt64
  mut immutable_at : UInt64
  mut page : Page
  mut target : Entry
  mut code : FrameEntry
  mut account : Bool
}

///|
// Keep linked calls from different code pages resident together. This
// array holds only nullable references, with a Link allocated on a miss.
const LINK_COUNT = 16384

///|
// Sample infrequently with an odd stride so a small power-of-two
// cycle contributes different edges. This only selects compiler work.
const EDGE_PERIOD = 4093

///|
const STABLE_SAMPLES = 8

///|
fn link_index(pc : UInt64) -> Int32 {
  let mix = (pc ^ (pc >> 28)).to_int()
  (mix ^ (mix >> 14)) & (LINK_COUNT - 1)
}

///|
fn Link::matches(
  link : Link,
  pc : UInt64,
  epoch : UInt64,
  mapping : UInt64,
) -> Bool {
  link.pc == pc &&
  (link.epoch == epoch || (mapping != 0UL && link.immutable_at == mapping))
}

///|
/// Use the same slot as the compiled link, with independent storage so
/// interpreter hits cannot displace compiled code. Only the counter and
/// its page survive a hit. The page can still release decoded instructions.
priv struct WarmLink {
  mut pc : UInt64
  mut page : Page
  mut visits : Ref[Int32]
}

///|
priv struct Live {
  cpu : @interpreter.Cpu
  mut direct : Tier0?
  bus : @interpreter.Bus
  pages : Map[UInt64, Page]
  links : FixedArray[Link?]
  warm : FixedArray[WarmLink?]
  next : FuncRef[(UInt64, UInt64) -> UInt64]
  mut current : FuncRef[(UInt64, UInt64) -> Bool]?
  mut mapping : FuncRef[() -> UInt64]?
  mut last_epoch : UInt64
  mut last_mapping : UInt64
  mut pending : Bool
  mut warmup : Int32
  mut sweep_after : Int32
  mut caller : UInt64
  mut callee : UInt64
  mut edge_epoch : UInt64
  ready : Array[UInt64]
  pairs : Array[UInt64]
  mut tick : Int32
  counters : FixedArray[UInt64]?
  records : Array[Sample]
  edges : Array[UInt64]
  mut clock : FuncRef[() -> Double]?
  mut price_loops : Bool
  mut timer : DispatchTimer?
  assessed : Array[(UInt64, Trial)]
}

///|
let live : Ref[Live?] = Ref(None)

///|
#export_name("adapter")
pub fn adapter(
  maximum : UInt64,
  versioned : Bool,
  epoch_address : UInt64,
  cache_offset : Int32,
  trace : Bool,
  sole_thread : Bool,
) -> Int32 {
  process_epoch.val = epoch_address
  translation_tags.val = cache_offset != 0
  product.bytes = @wasm.adapter(
    maximum,
    versioned~,
    epoch_address~,
    cache_offset~,
    trace~,
    sole_thread~,
  )
  product.bytes.length()
}

///|
#export_name("buildAdapter")
pub fn build_adapter(maximum : UInt64) -> Int32 {
  product.bytes = @wasm.adapter(maximum, versioned=true, bundled=true)
  product.bytes.length()
}

///|
#export_name("bindAdapter")
pub fn bind_adapter(epoch_address : UInt64, cache_offset : Int32) -> Unit {
  process_epoch.val = epoch_address
  translation_tags.val = cache_offset != 0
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
  restore : FuncRef[(UInt64, FixedArray[UInt64], Int32) -> Unit],
  save : FuncRef[(UInt64, FixedArray[UInt64], Int32, UInt64, UInt64) -> Unit],
  versioned : Bool,
  next : FuncRef[(UInt64, UInt64) -> UInt64],
) -> Unit {
  let bus : @interpreter.Bus = {
    frame,
    shared,
    versioned,
    copies: if trace {
      Some(FixedArray::make(@interpreter.REPLAY_COUNTERS, 0UL))
    } else {
      None
    },
    page,
    load,
    store,
    sync,
    restore,
    save,
    access: None,
    transfer: None,
    packed: None,
    probe: None,
    heat: None,
  }
  let cpu = @interpreter.Cpu::new(0UL, 0, bus=Some(bus))
  live.val = Some({
    cpu,
    direct: None,
    bus,
    pages: Map([]),
    links: FixedArray::make(LINK_COUNT, None),
    warm: FixedArray::make(LINK_COUNT, None),
    next,
    current: None,
    mapping: None,
    last_epoch: 0UL,
    last_mapping: 0UL,
    pending: false,
    // Negative disables warm links. Zero interprets without promotion.
    warmup: -1,
    sweep_after: -1,
    caller: 0UL,
    callee: 0UL,
    edge_epoch: 0UL,
    ready: [],
    pairs: [],
    tick: EDGE_PERIOD,
    records: [],
    edges: [],
    clock: None,
    price_loops: false,
    timer: None,
    assessed: [],
    counters: if trace {
      Some(FixedArray::make(8, 0UL))
    } else {
      None
    },
  })
}

///|
#export_name("connectMove")
pub fn connect_move(
  access : FuncRef[
    (UInt64, UInt64, Int32, UInt64, FixedArray[UInt64]) -> UInt64,
  ],
) -> Unit {
  if live.val is Some(l) && l.bus.versioned {
    l.bus.access = Some(access)
  }
}

///|
#export_name("connectTransfer")
pub fn connect_transfer(
  transfer : FuncRef[
    (UInt64, UInt64, Int32, UInt64, FixedArray[UInt64]) -> UInt64,
  ],
  probe : FuncRef[(UInt64, UInt64) -> UInt64],
) -> Unit {
  if live.val is Some(l) && l.bus.versioned {
    l.bus.transfer = Some(transfer)
    l.bus.probe = Some(probe)
  }
}

///|
#export_name("connectPacked")
pub fn connect_packed(
  packed : FuncRef[(Int32, Int32, Int32, FixedArray[UInt64]) -> Int32],
) -> Unit {
  if live.val is Some(l) {
    l.bus.packed = Some(packed)
  }
}

///|
#export_name("connectMapping")
pub fn connect_mapping(read : FuncRef[() -> UInt64]) -> Unit {
  if live.val is Some(l) {
    l.mapping = Some(read)
  }
}

///|
#export_name("connectCode")
pub fn connect_code(current : FuncRef[(UInt64, UInt64) -> Bool]) -> Unit {
  if live.val is Some(l) {
    l.current = Some(current)
  }
}

///|
#export_name("connectHeat")
pub fn connect_heat(
  charge : FuncRef[(UInt64, Int32, Int32, Int32) -> Int32],
) -> Unit {
  if live.val is Some(l) {
    l.bus.heat = Some(charge)
  }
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
fn Live::ensure(self : Live, base : UInt64, epoch : UInt64) -> Page {
  if self.pages.get(base) is Some(page) {
    return page
  }
  let page : Page = {
    image: None,
    warm: None,
    visits: Map([]),
    entries: Map([]),
    packed: None,
    interpreted: false,
    exit_pc: 0UL,
    has_exit: false,
    linked_epoch: epoch,
    immutable_at: 0UL,
    dependencies: false,
    borrowed: [],
    epoch,
  }
  self.pages[base] = page
  page
}

///|
fn Page::lookup(self : Page, pc : UInt64) -> Entry? {
  if self.packed is Some(p) && @interpreter.linked(p.bits, pc) {
    return Some(p.target)
  }
  self.entries.get(pc)
}

///|
fn Live::refill(
  self : Live,
  pc : UInt64,
  epoch : UInt64,
  slot : Int32,
  link : Link?,
  mapping : UInt64,
) -> Link? {
  if self.counters is Some(c) {
    c[4] += 1UL
  }
  let base = pc & 0xfffffffffffff000UL
  // Replacing an entry and dropping a page both unlink the PC. A
  // generation miss can therefore reuse the exact cached page and
  // target after proving that this page still names the same code.
  let warm = self.warm[slot]
  let page = if link is Some(c) && c.pc == pc {
    c.page
  } else if warm is Some(w) && w.pc == pc {
    w.page
  } else {
    guard self.pages.get(base) is Some(page) else { return None }
    page
  }
  if mapping != 0UL && page.immutable_at == mapping {
    page.linked_epoch = epoch
  } else if page.linked_epoch != epoch {
    guard self.current is Some(current) && current(base, page.epoch) else {
      return None
    }
    // All borrowed code was validated at the owner's last full epoch.
    // Prove each raw snapshot against that same epoch. Neither cached
    // validation nor links of a borrowed page can certify other code.
    if page.dependencies {
      guard !page.borrowed.is_empty() else { return None }
      for other in page.borrowed {
        guard current(other, page.epoch) else { return None }
      }
    }
    // Share the proof only with other links on the same page.
    // Compilers still require the host and page.epoch to agree.
    page.linked_epoch = epoch
    page.immutable_at = mapping
  }
  if link is Some(c) && c.pc == pc {
    c.epoch = epoch
    c.immutable_at = page.immutable_at
    return Some(c)
  }
  // Installation unlinks the exact PC before changing either table.
  // A valid warm hit can therefore resume without another map lookup.
  if warm is Some(w) && w.pc == pc {
    return None
  }
  guard page.lookup(pc) is Some(target) else {
    if self.warmup >= 0 &&
      page.visits.get(pc) is Some(visits) &&
      visits.val != 0 &&
      visits.val != @interpreter.INSTALLED {
      if warm is Some(w) {
        w.pc = pc
        w.page = page
        w.visits = visits
      } else {
        self.warm[slot] = Some({ pc, page, visits, })
      }
    }
    return None
  }
  let account = self.counters is Some(_) ||
    target.remaining != 0UL ||
    (target.tier == 2 && target.trial is Some(t) && t.left > 0)
  if link is Some(c) {
    c.pc = pc
    c.epoch = epoch
    c.immutable_at = page.immutable_at
    c.page = page
    c.target = target
    c.code = target.code
    c.origin = target.origin
    c.arg = target.arg
    c.preserved = target.preserved
    c.account = account
  } else {
    self.links[slot] = Some({
      pc,
      epoch,
      immutable_at: page.immutable_at,
      page,
      target,
      code: target.code,
      origin: target.origin,
      arg: target.arg,
      preserved: target.preserved,
      account,
    })
  }
  self.links[slot]
}

///|
#export_name("keepPage")
pub fn keep_page(epoch : UInt64, bind_templates : Bool) -> Unit {
  if live.val is Some(l) {
    if bind_templates && session.image.long_mode {
      session.image.track_returns()
    }
    let page = l.ensure(session.image.base, epoch)
    page.image = Some(session.image)
    page.warm = if session.image.long_mode || l.direct is Some(_) {
      Some(@interpreter.WarmPage::new(session.image, page.visits))
    } else {
      None
    }
  }
}

///|
/// Loading an already compiled page requires no second byte snapshot or
/// decoder graph. Keep the sparse representation for small modules,
/// profiling counters and any additional module covering the same page.
#export_name("linkPage")
pub fn link_page(
  base : UInt64,
  epoch : UInt64,
  run : FrameEntry,
  packed : Bool,
  dependencies : Bool,
) -> Bool {
  guard live.val is Some(l) else { return false }
  let page = l.ensure(base, epoch)
  if dependencies {
    page.dependencies = true
    page.immutable_at = 0UL
  }
  if packed && l.counters is None && page.packed is None {
    page.packed = Some({
      bits: FixedArray::make(64, 0UL),
      size: 0,
      target: {
        code: run,
        origin: base,
        arg: 0UL,
        preserved: 0,
        remaining: 0UL,
        tier: 3,
        samples_left: -1,
        candidate: 0UL,
        stable: None,
        sample: None,
        trial: None,
      },
    })
    return true
  }
  false
}

///|
fn Live::unlink(self : Live, pc : UInt64) -> Unit {
  let slot = link_index(pc)
  if self.warm[slot] is Some(w) && w.pc == pc {
    self.warm[slot] = None
  }
  if self.links[slot] is Some(c) && c.pc == pc {
    self.links[slot] = None
  }
}

///|
#export_name("dropPage")
pub fn drop_page(base : UInt64) -> Unit {
  if live.val is Some(l) && l.pages.get(base) is Some(page) {
    // Invalidating one code page should cost only its own entries.
    // Unpacked compiled entries also have a visit counter (set to -1).
    for pc, _ in page.visits {
      l.unlink(pc)
    }
    if page.packed is Some(p) {
      for i, bits in p.bits {
        let mut pending = bits
        while pending != 0UL {
          l.unlink(base + (i * 64 + pending.ctz()).to_uint64())
          pending = pending & (pending - 1UL)
        }
      }
    }
    l.pages.remove(base)
  }
}

///|
fn TemplateCache::clear(self : TemplateCache) -> Unit {
  self.variants.clear()
  self.catalog.clear()
  self.patterns.clear()
  self.seq = 0
}

///|
#export_name("clearPages")
pub fn clear_pages() -> Unit {
  template_cache.clear()
  if live.val is Some(l) {
    l.cpu.discard_decodes()
    l.pages.clear()
    l.links.fill(None)
    l.warm.fill(None)
    l.last_epoch = 0UL
    l.last_mapping = 0UL
    l.pending = false
    l.ready.clear()
    l.assessed.clear()
    l.pairs.clear()
    l.tick = EDGE_PERIOD
  }
}

///|
/// A parked thread can reconstruct decoded images from its immutable
/// snapshots. Keep counters and typed links so wakeups do not have to
/// warm or compile them again. No guest memory or callbacks are used.
#export_name("park")
pub fn park() -> Int32 {
  template_cache.clear()
  let mut released = 0
  if live.val is Some(l) {
    l.cpu.discard_decodes()
    // These links can only resume with a resident image. The counters
    // on each page and all compiled links remain valid across a park.
    l.warm.fill(None)
    for _, page in l.pages {
      if page.image is Some(_) {
        page.image = None
        page.warm = None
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
  template_cache.clear()
  if live.val is Some(l) {
    for _, page in l.pages {
      if page.interpreted {
        page.interpreted = false
      } else {
        page.image = None
        page.warm = None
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
fn warmed_together(seen : Int32, heat : Int32) -> Bool {
  seen >= 2 && seen.to_int64() * 4L >= heat.to_int64()
}

///|
/// Page-relative hints for a background compiler. A local destination
/// needs two visits to join a region. Counts beyond that only affect
/// root selection, which still happens on the CPU that observed them.
let baseline_hints : Array[Int32] = []

///|
const INDIRECT_HINT : Int32 = 1 << 24

///|
/// On a sweep every visited PC is a root. One hint preserves the
/// original visit count without copying the entire list twice.
const SWEEP_HINT : Int32 = 1 << 25

///|
/// Private inlining uses the original checked instructions. A pending
/// baseline and a promoted callee can both contribute those bytes.
fn Page::jit_candidate(self : Page, pc : UInt64) -> Bool {
  (self.entries.get(pc) is Some(e) && (e.tier == 1 || e.tier == 2)) ||
  (self.visits.get(pc) is Some(v) && v.val == @interpreter.COMPILING)
}

///|
#export_name("baselineProfile")
pub fn baseline_profile(root : UInt64, bind : Bool) -> Int32 {
  // A second, speculative request may refer to a different warm page.
  // Keep the current decoder selected for the interpreter resuming here.
  guard live.val is Some(l) &&
    l.pages.get(root & 0xfffffffffffff000UL) is Some(page) &&
    page.image is Some(image) &&
    page.visits.get(root) is Some(cell) else {
    return -1
  }
  let heat = cell.val
  // A regular sequence of non-returning blocks can be verified from
  // page bytes alone. A table of callees can instead bind a private
  // template, whose per-entry arguments belong to this interpreter.
  let sweep = heat == 1 &&
    !image.many_returns() &&
    @interpreter.first_sweep(page.visits, image)
  if (heat <= 1 && !sweep) ||
    (bind && image.many_returns() && page.visits.length() >= 32) {
    return -1
  }
  // A single-page job cannot borrow a hot neighbor. Discover the private
  // region here so the worker receives all required page snapshots.
  fn private_edge(pc : UInt64) -> Bool {
    let other_base = pc & 0xfffffffffffff000UL
    guard other_base != image.base &&
      l.pages.get(other_base) is Some(other) &&
      other.epoch == page.epoch &&
      other.image is Some(_) else {
      return false
    }
    if other.jit_candidate(pc) {
      return true
    }
    other.visits.get(pc) is Some(v) &&
    v.val >= 2 &&
    v.val >= heat - 1 &&
    v.val <= heat
  }
  if page.has_exit && private_edge(page.exit_pc) {
    return -1
  }
  product.starts.clear()
  product.starts.push(root)
  baseline_hints.clear()
  if sweep {
    baseline_hints.push(SWEEP_HINT | (root - image.base).to_int())
  }
  for pc, visits in page.visits {
    if visits.val >= 2 {
      baseline_hints.push((pc - image.base).to_int())
    }
    if pc != root && (sweep || warmed_together(visits.val, heat)) {
      product.starts.push(pc)
    }
  }
  let mut private_target = false
  image.each_indirect(fn(offset, target) {
    let delta = target - image.base
    if delta < 4096UL {
      baseline_hints.push(INDIRECT_HINT | (offset << 12) | delta.to_int())
    } else if private_edge(target) {
      private_target = true
    }
  })
  if private_target {
    -1
  } else {
    baseline_hints.length()
  }
}

///|
#export_name("baselineHint")
pub fn baseline_hint(i : Int32) -> Int32 {
  baseline_hints[i]
}

///|
#export_name("blockWeight")
pub fn block_weight(base : UInt64, offset : Int32) -> UInt64 {
  guard live.val is Some(l) &&
    l.pages.get(base) is Some(page) &&
    page.warm is Some(warm) else {
    return 0UL
  }
  warm.weight(offset)
}

///|
#export_name("warmSuccessor")
pub fn warm_successor(base : UInt64, offset : Int32) -> UInt64 {
  let pc = base + offset.to_uint64()
  guard live.val is Some(l) &&
    l.pages.get(base) is Some(page) &&
    page.warm is Some(warm) &&
    warm.successor(offset) is Some(target) &&
    target != pc &&
    l.pages.get(target & 0xfffffffffffff000UL) is Some(peer) &&
    peer.epoch == page.epoch &&
    peer.image is Some(_) &&
    peer.visits.get(target) is Some(v) &&
    v.val >= 16 &&
    page.visits.get(pc) is Some(source) &&
    v.val.to_int64() * 8L >= source.val.to_int64() else {
    return pc
  }
  target
}

///|
#export_name("indirectSite")
pub fn indirect_site(base : UInt64, offset : Int32) -> Int32 {
  guard live.val is Some(l) &&
    l.pages.get(base) is Some(page) &&
    page.warm is Some(warm) else {
    return -1
  }
  warm.indirect_site(offset)
}

///|
#export_name("measureCompile")
pub fn measure_compile(mark : FuncRef[(Int32, Int32) -> Unit]) -> Unit {
  observe_compile.val = Some(fn(stage, count) { mark(stage, count) })
}

///|
/// Only the origin page can be shared by a single-page job. A parked
/// interpreter may have dropped its image since the original request.
#export_name("localEdges")
pub fn local_edges(base : UInt64) -> Int32 {
  baseline_hints.clear()
  if live.val is Some(l) &&
    l.pages.get(base) is Some(page) &&
    page.image is Some(image) {
    image.each_indirect(fn(offset, target) {
      let delta = target - base
      if delta < 4096UL {
        baseline_hints.push(INDIRECT_HINT | (offset << 12) | delta.to_int())
      }
    })
  }
  baseline_hints.length()
}

///|
let region_edges : Array[UInt64] = []

///|
/// Only the active CPU collects these pairs. The adapter filters out
/// unrelated targets and converts the rest to offsets before sending.
#export_name("regionEdges")
pub fn read_region_edges(base : UInt64) -> Int32 {
  region_edges.clear()
  if live.val is Some(l) &&
    l.pages.get(base) is Some(page) &&
    page.image is Some(image) {
    image.each_indirect(fn(offset, target) {
      region_edges.push(base + offset.to_uint64())
      region_edges.push(target)
    })
  }
  region_edges.length()
}

///|
#export_name("regionEdge")
pub fn region_edge(i : Int32) -> UInt64 {
  region_edges[i]
}

///|
/// Reconstruct only local control flow. An unpredicted destination
/// always exits through the actual PC in the architectural frame.
#export_name("applyBaselineHint")
pub fn apply_baseline_hint(hint : Int32) -> Unit {
  let image = session.image
  let pc = image.base + (hint & 4095).to_uint64()
  if (hint & INDIRECT_HINT) != 0 {
    image.observe_indirect(image.base + ((hint >> 12) & 4095).to_uint64(), pc)
  } else {
    if product.observed is None {
      product.observed = Some(Map([]))
    }
    let visits = if (hint & SWEEP_HINT) != 0 { 1 } else { 2 }
    product.observed.unwrap()[pc] = Ref(visits)
  }
}

///|
/// Only the next synchronous compile may use this page's observations.
#export_name("observeBranches")
pub fn observe_branches(across : Bool, regroup : Bool) -> Unit {
  if live.val is Some(l) && l.pages.get(session.image.base) is Some(page) {
    if regroup {
      // Rebuild only the two known sets of blocks. Keep indirect
      // predictions for fast links but allow no new page discovery.
      let roots = Map([])
      for pc in product.entries {
        roots[pc] = true
      }
      product.observed = Some(Map([]))
      product.neighbor = Some(fn(pc) {
        guard roots.contains(pc) &&
          l.pages.get(pc & 0xfffffffffffff000UL) is Some(other) &&
          other.epoch == page.epoch else {
          return None
        }
        other.image
      })
      return
    }
    product.observed = Some(page.visits)
    if across && product.entries.length() == 1 {
      // Borrow only decoded pages that ran under the same generation.
      // Only open another page for an entry that warmed in step with
      // this root. Give an already selected page room for inner branches.
      let root = product.entries[0]
      let heat = if page.visits.get(root) is Some(v) { v.val } else { 0 }
      let sweep = heat == 1 &&
        @interpreter.first_sweep(page.visits, session.image)
      // Several independent entries can warm together through indirect
      // calls. Give them one compilation and one dispatch table. Keep
      // one-off code and much colder paths in the interpreter.
      for other, cell in page.visits {
        let seen = cell.val
        if other != root && (sweep || warmed_together(seen, heat)) {
          product.entries.push(other)
        }
      }
      // The last compiled entry may itself have inlined a different
      // caller. A regular sweep also has the last actual interpreter
      // exit on this page as evidence for a common continuation.
      let caller = if sweep && page.has_exit {
        Some(page.exit_pc)
      } else if l.callee == root &&
        l.edge_epoch == page.epoch &&
        l.caller != root {
        Some(l.caller)
      } else if page.has_exit &&
        l.pages.get(page.exit_pc & 0xfffffffffffff000UL) is Some(previous) &&
        previous.epoch == page.epoch &&
        previous.visits.get(page.exit_pc) is Some(site) &&
        site.val == @interpreter.COMPILING {
        Some(page.exit_pc)
      } else {
        None
      }
      product.continuation = caller
      let peers = Map([])
      product.borrowed = Some(page.borrowed)
      // A page already linked across modules may contain the caller.
      // Do not duplicate that cycle when its other side warms later.
      product.leaf = Some(fn(pc) {
        let base = pc & 0xfffffffffffff000UL
        guard l.pages.get(base) is Some(other) &&
          other.epoch == page.epoch &&
          !other.dependencies &&
          other.jit_candidate(pc) else {
          return None
        }
        other.image
      })
      let mut rejoin = None
      product.neighbor = Some(fn(pc) {
        let base = pc & 0xfffffffffffff000UL
        guard l.pages.get(base) is Some(other) && other.epoch == page.epoch else {
          return None
        }
        let visits = if other.visits.get(pc) is Some(v) { v.val } else { 0 }
        // A new indirect destination may be returning to a caller
        // that has already compiled. Only reopen that page after
        // observing the reverse transition from the exact entry.
        if (caller == Some(pc) || rejoin == Some(base)) &&
          visits < 0 &&
          other.jit_candidate(pc) &&
          other.image is Some(_) {
          peers[base] = true
          rejoin = Some(base)
          return other.image
        }
        if visits >= 2 &&
          visits >= (if peers.contains(base) { heat / 2 } else { heat - 1 }) &&
          visits <= heat &&
          other.image is Some(_) {
          peers[base] = true
          other.image
        } else {
          None
        }
      })
    }
  }
}

///|
/// A private module entered from several pages has to prove its
/// complete set of snapshots from each of those origins.
#export_name("borrow")
pub fn borrow(base : UInt64, other : UInt64) -> Unit {
  if live.val is Some(l) && l.pages.get(base) is Some(page) {
    if !page.borrowed.contains(other) {
      page.borrowed.push(other)
    }
    page.dependencies = true
    page.immutable_at = 0UL
  }
}

///|
#export_name("pairCount")
pub fn pair_count() -> Int32 {
  guard live.val is Some(l) else { return 0 }
  l.pairs.length() / 2
}

///|
#export_name("takePair")
pub fn take_pair() -> UInt64 {
  guard live.val is Some(l) else { abort("not connected") }
  l.pairs.pop().unwrap()
}

///|
#export_name("markJit")
pub fn mark_jit(
  base : UInt64,
  pc : UInt64,
  run : FrameEntry,
  remaining : UInt64,
  tier : Int32,
  packed : Bool,
  sample_edges : Bool,
  preserved : Int32,
  label : Int32,
) -> Unit {
  install_entry(
    base,
    pc,
    run,
    remaining,
    tier,
    packed,
    sample_edges,
    base,
    label.to_uint64(),
    preserved~,
  )
}

///|
/// A join stays at the original tier. Retain each entry's promotion
/// budget and any measurements comparing it to the baseline.
#export_name("markJoined")
pub fn mark_joined(
  base : UInt64,
  pc : UInt64,
  run : FrameEntry,
  origin : UInt64,
  preserved : Int32,
  label : Int32,
) -> Unit {
  guard live.val is Some(l) &&
    l.pages.get(base) is Some(page) &&
    page.entries.get(pc) is Some(old) else {
    return
  }
  install_entry(
    base,
    pc,
    run,
    old.remaining,
    old.tier,
    false,
    true,
    origin,
    label.to_uint64(),
    preserved~,
  )
  if page.entries.get(pc) is Some(joined) {
    joined.trial = old.trial
  }
}

///|
/// Every externally callable entry in a relocated multi-page module
/// shares the same origin, even if the PC belongs to a different page.
#export_name("markRegion")
pub fn mark_region(
  base : UInt64,
  pc : UInt64,
  run : FrameEntry,
  origin : UInt64,
  preserved : Int32,
  label : Int32,
) -> Unit {
  install_entry(
    base,
    pc,
    run,
    0UL,
    2,
    false,
    false,
    origin,
    label.to_uint64(),
    preserved~,
  )
}

///|
/// Only the fresh, local compiler has these bindings. Shared modules,
/// host entries and repairs must retain the page-based calling convention.
#export_name("markBound")
pub fn mark_bound(
  base : UInt64,
  pc : UInt64,
  run : FrameEntry,
  index : Int32,
  entry : Int32,
  remaining : UInt64,
) -> Unit {
  let group = template_cache.variants[index].0
  guard pc - base < 4096UL && pc == template_entry(group, entry) else {
    abort("template entry does not match this code page")
  }
  let binding = group.bindings[entry / group.blocks.length()]
  install_entry(
    base,
    pc,
    run,
    remaining,
    1,
    false,
    false,
    binding.origin,
    binding.values,
  )
}

///|
/// A template's arguments belong to a single CPU. Copy them only if
/// an upgrade actually displaces that link, even after a park.
#export_name("boundValue")
pub fn bound_value(base : UInt64, pc : UInt64, origin : Bool) -> UInt64 {
  guard live.val is Some(l) &&
    l.pages.get(base) is Some(page) &&
    page.entries.get(pc) is Some(entry) else {
    abort("missing template binding")
  }
  if origin {
    entry.origin
  } else {
    entry.arg
  }
}

///|
#export_name("restoreBound")
pub fn restore_bound(
  base : UInt64,
  pc : UInt64,
  run : FrameEntry,
  origin : UInt64,
  arg : UInt64,
) -> Unit {
  install_entry(base, pc, run, 0UL, 1, false, false, origin, arg)
}

///|
fn install_entry(
  base : UInt64,
  pc : UInt64,
  run : FrameEntry,
  remaining : UInt64,
  tier : Int32,
  packed : Bool,
  sample_edges : Bool,
  origin : UInt64,
  arg : UInt64,
  preserved~ : Int32 = 0,
) -> Unit {
  if live.val is Some(l) && l.pages.get(base) is Some(page) {
    // Upgrades and speculative guard repairs replace a single entry
    // without advancing the executable mapping generation.
    l.unlink(pc)
    if page.warm is Some(warm) {
      warm.discard(pc)
    }
    if page.packed is Some(p) {
      let i = (pc.to_int() >> 6) & 63
      let bit = 1UL << (pc.to_int() & 63)
      let exists = (p.bits[i] & bit) != 0UL
      if packed {
        p.bits[i] = p.bits[i] | bit
        if !exists {
          p.size += 1
        }
        page.visits.remove(pc)
        page.entries.remove(pc)
        return
      }
      if exists {
        p.bits[i] = p.bits[i] & bit.lnot()
        p.size -= 1
      }
    }
    page.visits[pc] = Ref(@interpreter.INSTALLED)
    let sample = if l.counters is Some(_) {
      let s : Sample = {
        calls: 0UL,
        retired: 0UL,
        longest: 0UL,
        misses: 0UL,
        short: 0UL,
        samples: 0UL,
        ns: 0UL,
        measured: 0UL,
      }
      l.records.push(s)
      Some(s)
    } else {
      None
    }
    let trial = if tier == 2 &&
      page.entries.get(pc) is Some({ tier: 1, trial: Some(t), .. }) {
      let rate = t.rate()
      if rate > 0.0 {
        Some(Trial::new(t.clock, rate))
      } else {
        None
      }
    } else {
      None
    }
    page.entries[pc] = {
      origin,
      arg,
      preserved,
      code: run,
      remaining,
      tier,
      sample,
      trial,
      samples_left: if sample_edges {
        STABLE_SAMPLES
      } else {
        -1
      },
      candidate: 0UL,
      stable: None,
    }
  }
}

///|
/// Calls, retired baseline instructions, optimized instructions and AOT.
#export_name("jitCounter")
pub fn jit_counter(slot : Int32) -> UInt64 {
  guard slot >= 0 && live.val is Some(l) && l.counters is Some(c) else {
    return 0UL
  }
  if slot >= 8 {
    let copies = l.bus.copies.unwrap()
    if slot - 8 < copies.length() {
      copies[slot - 8]
    } else {
      0UL
    }
  } else {
    c[slot]
  }
}

///|
/// Drain sampled transfers only when emitting a detailed trace. The
/// bounded buffer holds no page or module references.
#export_name("edgeCount")
pub fn edge_count() -> Int32 {
  guard live.val is Some(l) else { return 0 }
  l.edges.length() / 4
}

///|
#export_name("takeEdge")
pub fn take_edge() -> UInt64 {
  live.val.unwrap().edges.pop().unwrap()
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
    5 => s.samples
    6 => s.ns
    7 => s.measured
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
    if kind is (2 | 3) && page.packed is Some(p) {
      count += p.size
    }
    match kind {
      0 => if page.image is Some(_) { count += 1 }
      1 => if page.image is Some(image) { count += image.cached() }
      2 => count += page.visits.length()
      4 => if page.warm is Some(warm) { count += warm.retained_steps() }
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
pub fn run_page(budget : UInt64, threshold : Int32, sweep : Bool) -> UInt64 {
  guard live.val is Some(l) else { abort("interpreter not bound") }
  let page = l.pages[session.image.base]
  page.interpreted = true
  if sweep && threshold >= 0 {
    if l.sweep_after < 0 {
      l.sweep_after = threshold
    }
    l.warmup = threshold
  }
  if l.direct is Some(t) && page.warm is Some(_) {
    let n = l.execute_frame(
      t,
      page,
      session.image,
      budget,
      threshold,
      sweep,
      false,
    )
    if sweep && threshold >= 0 && n > 0UL && n < budget && t.stop == 1UL {
      let pc = (l.next)(l.bus.frame, page.epoch)
      if pc != 0xffffffffffffffffUL {
        return n + l.chain(budget - n, page.epoch, l.next, pc, false)
      }
    }
    return n
  }
  l.cpu.restore(l.bus)
  let n = if threshold < 0 {
    // A short slice finishes inside the current fragment (-1). For an
    // independent entry guard failure (-2) stop at the next branch, so
    // an unrelated hot loop on the same page can re-enter compiled code.
    l.cpu.run(session.image, budget, one_block=threshold == -2)
  } else {
    l.interpret(page, session.image, budget, threshold, sweep)
  }
  let stop = l.cpu.stop
  if sweep && n != 0UL && stop is Outside {
    page.exit_pc = l.cpu.read(@ir.PC)
    page.has_exit = true
  }
  // A known link can finish this same slice, even if the first
  // instructions required interpretation. Only the original page
  // can ask its caller to compile an as-yet untranslated entry.
  if sweep &&
    n != 0UL &&
    threshold >= 0 &&
    (
      stop is Outside ||
      (stop is Promote && page.lookup(l.cpu.read(@ir.PC)) is Some(_))
    ) {
    // The interpreter can pass its resident banks straight to a warm
    // successor when the process publishes the epoch in shared memory.
    // A generation mismatch still leaves a complete frame for refetch.
    let addr = process_epoch.val
    if addr != 0UL {
      let pc = l.cpu.read(@ir.PC)
      if n < budget &&
        pc != 0xffffffffffffffffUL &&
        (l.bus.sync)(addr, 3) == page.epoch {
        return n + l.chain(budget - n, page.epoch, l.next, pc, true)
      }
      l.cpu.save(l.bus, reason(Outside), 0UL)
      return n
    }
    l.cpu.save(l.bus, reason(Outside), 0UL)
    let pc = (l.next)(l.bus.frame, page.epoch)
    if pc == 0xffffffffffffffffUL {
      return n
    }
    return n + l.chain(budget - n, page.epoch, l.next, pc, false)
  }
  l.cpu.save(l.bus, reason(stop), fault_address(stop))
  n
}

///|
fn Live::interpret(
  l : Live,
  page : Page,
  image : @ir.Image,
  budget : UInt64,
  threshold : Int32,
  sweep : Bool,
  first_visit~ : Ref[Int32]? = None,
) -> UInt64 {
  let packed = match page.packed {
    Some(p) => Some(p.bits)
    None => None
  }
  l.cpu.run(
    image,
    budget,
    visits=Some(page.visits),
    warm=page.warm,
    first_visit~,
    threshold~,
    packed~,
    sweep~,
    sweep_after=l.sweep_after,
  )
}

///|
/// A typed chain can return to warmup without a trip to the page
/// dispatcher. Require both a current snapshot and an earlier visit.
/// First use still checks for host entries and ready page modules.
fn Live::revisit(
  l : Live,
  w : WarmLink,
  image : @ir.Image,
  budget : UInt64,
  resident : Bool,
  continuous : Bool,
  kept : Int32,
) -> UInt64 {
  let page = w.page
  page.interpreted = true
  if !resident {
    l.cpu.resume_at(l.bus, w.pc, kept)
  }
  let n = l.interpret(
    page,
    image,
    budget,
    l.warmup,
    true,
    first_visit=Some(w.visits),
  )
  if l.counters is Some(c) {
    c[5] += 1UL
    c[6] += n
  }
  if l.cpu.stop is Outside && n != 0UL {
    page.exit_pc = l.cpu.read(@ir.PC)
    page.has_exit = true
  }
  match l.cpu.stop {
    // Only the host knows which page to compile. Leave an untouched
    // frame on a miss at the first instruction. After making progress,
    // look for a compiled successor before returning to the host.
    Promote if n == 0UL => return 0UL
    Outside | Promote if continuous => ()
    Promote => l.cpu.save(l.bus, reason(Outside), 0UL)
    // The caller may have entered on a different page. Resolve its
    // missing suffix against the actual decoder's window.
    Decode(Truncated) if image.code.length() == 4096 =>
      l.cpu.save(l.bus, 10, image.base + 4096UL)
    stop => l.cpu.save(l.bus, reason(stop), fault_address(stop))
  }
  n
}

///|
#export_name("deferJit")
pub fn defer_jit(base : UInt64, pc : UInt64, defer_entry : Bool) -> Unit {
  guard live.val is Some(l) &&
    l.pages.get(base) is Some(page) &&
    pc - base < 4096UL &&
    page.lookup(pc) is None else {
    return
  }
  if page.visits.get(pc) is Some(cell) {
    if defer_entry {
      cell.val = @interpreter.COMPILING
    } else if cell.val == @interpreter.COMPILING {
      cell.val = 0
    }
  } else if defer_entry {
    page.visits[pc] = Ref(@interpreter.COMPILING)
  }
}

///|
#export_name("validatePage")
pub fn validate_page(base : UInt64, epoch : UInt64, mapping : UInt64) -> Unit {
  if live.val is Some(l) && l.pages.get(base) is Some(page) {
    page.epoch = epoch
    page.linked_epoch = epoch
    // The dispatcher proved one raw image. A private link must still
    // certify all its other images before reusing this mapping.
    page.immutable_at = if page.dependencies { 0UL } else { mapping }
  }
}

///|
/// Service a queued upgrade at a normal dispatcher boundary before
/// entering another compiled region from the process host.
#export_name("pendingLinks")
pub fn pending_links(value : Bool) -> Unit {
  if live.val is Some(l) {
    l.pending = value
  }
}

///|
/// The Windows CPU has just reacquired a mapping lease. Only re-enter
/// the same worker and frame. A different leased frame must be rebound
/// by the dispatcher, which also drains promotion requests.
#export_name("runWarm")
pub fn run_warm(
  frame : UInt64,
  budget : UInt64,
  epoch : UInt64,
  pc : UInt64,
) -> UInt64 {
  guard live.val is Some(l) &&
    l.bus.frame == frame &&
    !l.pending &&
    l.ready.is_empty() &&
    l.assessed.is_empty() &&
    l.pairs.is_empty() &&
    l.counters is None else {
    return 0UL
  }
  l.chain(budget, epoch, l.next, pc, false)
}

///|
fn Live::account(l : Live, link : Link, n : UInt64) -> Unit {
  let bus = l.bus
  let frame = bus.frame
  let entry = link.target
  let pc = link.pc
  if l.counters is Some(c) {
    c[0] += 1UL
    c[entry.tier] += n
    if entry.sample is Some(s) {
      s.calls += 1UL
      s.retired += n
      match (bus.load)(frame + (@ir.SLOTS * 8).to_uint64(), 8) {
        24UL => s.short += 1UL
        25UL | 26UL => s.misses += 1UL
        _ => ()
      }
      if n > s.longest {
        s.longest = n
      }
    }
  }
  if entry.remaining != 0UL {
    if n >= MIN_TIMED && entry.trial is None && l.clock is Some(clock) {
      let budget = if l.price_loops { entry.remaining } else { 0UL }
      entry.trial = Some(Trial::new(clock, 0.0, budget~))
    }
    entry.remaining = @bounds.remaining(entry.remaining, n)
    if entry.remaining == 0UL {
      link.account = l.counters is Some(_)
      l.ready.push(pc)
    }
  }
}

///|
/// Never speculate on a target. The samples nominate code to put in
/// the same baseline module. Its regular dispatch checks the live PC.
fn Live::sample_edge(
  l : Live,
  from : UInt64,
  to : UInt64,
  tier : Int32,
  retired : UInt64,
) -> Unit {
  if l.counters is Some(c) {
    c[7] += 1UL
    if l.edges.length() < 4 * 4096 {
      l.edges.push(from)
      l.edges.push(to)
      l.edges.push(tier.to_uint64())
      l.edges.push(retired)
    }
  }
  guard l.links[link_index(from)] is Some(link) && link.pc == from else {
    return
  }
  let e = link.target
  // Disabled, stable and learning are distinct. An unchanged stable
  // edge only needs a comparison. A brief excursion cannot nominate
  // the previous pair a second time after an unsuccessful merge.
  if e.samples_left < 0 || (e.samples_left == 0 && e.candidate == to) {
    return
  }
  if e.stable is Some(previous) && previous == to {
    e.candidate = to
    e.samples_left = 0
    return
  }
  if e.samples_left == STABLE_SAMPLES || e.candidate != to {
    // A callee or return site may change after initialization. Require
    // another full stable window before nominating the new successor.
    e.candidate = to
    e.samples_left = STABLE_SAMPLES
  }
  e.samples_left -= 1
  if e.samples_left == 0 {
    e.stable = Some(to)
    if from != to {
      l.pairs.push(from)
      l.pairs.push(to)
    }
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
  next : FuncRef[(UInt64, UInt64) -> UInt64],
  _base : UInt64,
  start : UInt64,
) -> UInt64 {
  guard live.val is Some(l) else { abort("CPU not connected") }
  l.chain(budget, epoch, next, start, false)
}

///|
fn Live::chain(
  l : Live,
  budget : UInt64,
  epoch : UInt64,
  next : FuncRef[(UInt64, UInt64) -> UInt64],
  start : UInt64,
  from_page : Bool,
) -> UInt64 {
  if !from_page &&
    l.direct is Some(t) &&
    process_epoch.val != 0UL &&
    l.counters is None &&
    l.timer is None {
    return l.dispatch(t, budget, epoch, next, start, false)
  }
  l.dispatch((), budget, epoch, next, start, from_page)
}

///|
/// Specialize the same link validation, accounting, and promotion
/// loop for a process that keeps every tier in the frame. The generic
/// path also supports timing and a resident reference interpreter.
priv trait Dispatch {
  fn frame_cpu(Self) -> Tier0?
}

///|
impl Dispatch for Tier0 with fn frame_cpu(t) {
  Some(t)
}

///|
impl Dispatch for Unit with fn frame_cpu(_) {
  None
}

///|
fn[M : Dispatch] Live::dispatch(
  l : Live,
  mode : M,
  budget : UInt64,
  epoch : UInt64,
  next : FuncRef[(UInt64, UInt64) -> UInt64],
  start : UInt64,
  from_page : Bool,
) -> UInt64 {
  let process = mode.frame_cpu()
  let bus = l.bus
  let frame = bus.frame
  let mut retired = 0UL
  let mut pc = start
  let mut previous = start
  let links = l.links
  let mut tick = l.tick
  let timer = if process is None { l.timer } else { None }
  if timer is Some(t) {
    // Time transfers within this call only. A syscall, park or host
    // scheduling delay between invocations belongs to neither body.
    t.previous = -1
  }
  let mut resident = process is None && from_page
  // Start empty at every host boundary. A warm interpreter can keep
  // clean banks across any number of linked bodies that leave them
  // untouched. A host, packed or older entry clears all of them.
  let mut kept = 0
  // Only the direct epoch source can validate a transition without
  // consulting the frame. Keep the interpreter's registers live until
  // a compiled entry, a precise stop or a return to the dispatcher.
  let epoch_word = process_epoch.val
  let continuous = epoch_word != 0UL
  // Mapping changes also advance the code epoch. Cache the slower
  // clock across calls for that epoch. Always pass the code epoch
  // to generated code and check it at each edge.
  if epoch != l.last_epoch && l.mapping is Some(read) {
    l.last_epoch = epoch
    l.last_mapping = read()
  }
  let mapping = l.last_mapping
  while true {
    // Keep a hit in the loop. Only cross the map and allocate a link
    // when this slot cannot prove the PC's executable bytes are current.
    let slot = link_index(pc)
    // The compiled inner loop already tried its next link. An exact
    // warm hit needs no second lookup, even when leaving compiled code.
    // Installation always unlinks this PC before publication.
    let mut warm = l.warm[slot]
    let resolved = if warm is Some(w) &&
      w.pc == pc &&
      (
        w.page.linked_epoch == epoch ||
        (mapping != 0UL && w.page.immutable_at == mapping)
      ) {
      if w.page.linked_epoch != epoch {
        w.page.linked_epoch = epoch
      }
      None
    } else {
      let link = links[slot]
      if link is Some(c) && c.matches(pc, epoch, mapping) {
        link
      } else {
        let entry = l.refill(pc, epoch, slot, link, mapping)
        warm = l.warm[slot]
        entry
      }
    }
    if resolved is Some(entry) {
      if resident {
        l.cpu.save(bus, reason(Outside), 0UL)
        kept = l.cpu.loaded_banks()
        resident = false
      }
      // Keep a chain of compiled hits in one typed loop. Only resume
      // the mixed dispatcher when the next link needs resolution.
      for current = entry {
        if process is None {
          kept = kept & current.preserved
        }
        let started = if timer is Some(t) {
          t.begin(current.target.tier)
        } else {
          -1.0
        }
        let count = if current.account &&
          budget - retired >= MIN_TIMED &&
          current.target.trial is Some(t) &&
          t.left > 0 {
          l.timed(current, t, frame, epoch, budget - retired)
        } else {
          (current.code)(
            frame,
            current.origin,
            epoch,
            current.arg,
            budget - retired,
          )
        }
        if started >= 0.0 && timer is Some(t) {
          t.finish(started, current.target.tier, count, current.target.sample)
        }
        if current.account {
          l.account(current, count)
        }
        retired += count
        if count == 0UL || retired >= budget {
          l.tick = tick
          return retired
        }
        previous = pc
        pc = next(frame, epoch)
        if pc == 0xffffffffffffffffUL {
          l.tick = tick
          return retired
        }
        tick -= 1
        if tick == 0 {
          tick = EDGE_PERIOD
          l.sample_edge(previous, pc, current.target.tier, count)
        }
        guard links[link_index(pc)] is Some(hit) &&
          hit.matches(pc, epoch, mapping) else {
          break
        }
        continue hit
      }
      continue
    }
    guard l.warmup >= 0 &&
      warm is Some(w) &&
      w.pc == pc &&
      w.page.linked_epoch == epoch &&
      w.page.image is Some(image) &&
      w.visits.val != 0 &&
      w.visits.val != @interpreter.INSTALLED &&
      (l.warmup == 0 || w.visits.val < l.warmup) else {
      l.caller = previous
      l.callee = pc
      l.edge_epoch = epoch
      break
    }
    let started = if timer is Some(t) { t.begin(0) } else { -1.0 }
    let direct = process is Some(_) ||
      (l.direct is Some(_) && w.page.warm is Some(_))
    let n = if direct {
      if resident {
        l.cpu.save(bus, reason(Outside), 0UL)
      }
      kept = 0
      let n = l.execute_frame(
        match process {
          Some(t) => t
          None => l.direct.unwrap()
        },
        w.page,
        image,
        budget - retired,
        l.warmup,
        true,
        true,
      )
      if process is None && l.counters is Some(c) {
        c[5] += 1UL
        c[6] += n
      }
      n
    } else {
      l.revisit(w, image, budget - retired, resident, continuous, kept)
    }
    if started >= 0.0 && timer is Some(t) {
      t.finish(started, 0, n, None)
    }
    // A valid instruction can fault without retiring. Only promotion
    // at the initial PC means the entry needs dispatcher assistance.
    if n == 0UL &&
      (if direct {
        l.direct.unwrap().stop == 22UL
      } else {
        l.cpu.stop is Promote
      }) {
      l.caller = previous
      l.callee = pc
      l.edge_epoch = epoch
      if direct {
        resident = false
      }
      break
    }
    resident = !direct && continuous && l.cpu.stop is (Outside | Promote)
    retired += n
    if n == 0UL || retired >= budget {
      break
    }
    previous = pc
    pc = if process is Some(t) {
      // The generated loop just reported its committed PC and stop
      // reason. Only the generation has to be read again at this edge.
      if (t.stop != 1UL && t.stop != 22UL) || (bus.sync)(epoch_word, 3) != epoch {
        break
      }
      t.pc
    } else if resident {
      if (bus.sync)(epoch_word, 3) != epoch {
        break
      }
      l.cpu.read(@ir.PC)
    } else {
      next(frame, epoch)
    }
    if pc == 0xffffffffffffffffUL {
      break
    }
    tick -= 1
    if tick == 0 {
      tick = EDGE_PERIOD
      l.sample_edge(previous, pc, 0, n)
    }
  }
  if resident {
    l.cpu.save(bus, reason(Outside), 0UL)
  }
  l.tick = tick
  retired
}
