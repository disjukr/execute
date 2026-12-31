// SPDX-License-Identifier: MIT

///|
/// A branch needs a stable alternative. An indirect call can lose
/// its prediction without any individual replacement being stable.
priv enum PrefixWatch {
  Branch(Int32)
  Call(Int32, UInt64)
}

///|
/// A sparse entry owns one slot in the instance-local function table.
/// The slot contains only a function, never a frame or addresses of
/// another instance's linear storage.
priv struct Entry {
  slot : Int32
  origin : UInt64
  arg : UInt64
  tier : Int32
  polls : Bool
  mut remaining : UInt64
  mut trial : @promotion.Trial?
  mut samples_left : Int32
  mut prefix : PrefixWatch?
  mut candidate : UInt64
  mut stable : UInt64?
  sample : FixedArray[UInt64]?
}

///|
priv struct Dense {
  bits : FixedArray[UInt64]
  target : Entry
  mut size : Int32
}

///|
fn Dense::contains(self : Dense, pc : UInt64) -> Bool {
  (self.bits[(pc.to_int() >> 6) & 63] & (1UL << (pc.to_int() & 63))) != 0UL
}

///|
fn Page::lookup(self : Page, pc : UInt64) -> Entry? {
  if self.dense is Some(d) && d.contains(pc) {
    return Some(d.target)
  }
  self.entries.get(pc)
}

///|
const STABLE_SAMPLES = 8

///|
let next_slot : Ref[Int32] = Ref(1)

///|
let free_slots : Array[Int32] = []

///|
fn allocate() -> Int32 {
  if free_slots.pop() is Some(slot) {
    return slot
  }
  let slot = next_slot.val
  next_slot.val += 1
  slot
}

///|
extern "wasm" fn release_slot(slot : Int32) -> Unit = "registry" "releaseSlot"

///|
extern "wasm" fn reset_table() -> Unit = "registry" "resetTable"

///|
fn Entry::release(self : Entry) -> Unit {
  release_slot(self.slot)
  free_slots.push(self.slot)
}

///|
fn Snapshot::discard(self : Snapshot, offset : Int32) -> Unit {
  self.forget_ready(self.base + offset.to_uint64())
  if self.groups[offset >> 7] is Some(g) {
    if g[offset & 127] is Some(b) && b.words.length() > 0 {
      self.retained -= b.size.to_int()
    }
    g[offset & 127] = None
  }
  // An overlapping tape can still enter this instruction. Its bound
  // operands live until the whole snapshot is discarded.
}

///|
/// Dense AOT pages share one handle and a bitmap. Installing a sparse
/// replacement removes only the affected bit, even at unchanged epoch.
#export_name("registerPage")
pub fn register_page(
  base : UInt64,
  epoch : UInt64,
  dense : Bool,
  dependencies : Bool,
) -> Int32 {
  let page = ensure_page(base, epoch)
  if dependencies {
    page.dependencies = true
    page.probed = false
    page.immutable_at = 0UL
  }
  guard dense && !plan.trace && page.dense is None else { return 0 }
  let slot = allocate()
  page.dense = Some({
    bits: FixedArray::make(64, 0UL),
    target: {
      slot,
      origin: base,
      arg: 0UL,
      tier: 3,
      polls: false,
      remaining: 0UL,
      trial: None,
      samples_left: -1,
      prefix: None,
      candidate: 0UL,
      stable: None,
      sample: None,
    },
    size: 0,
  })
  slot
}

///|
/// Return a new or reusable table position. The Wasm caller writes the
/// function there before returning to the host. No dispatch can observe
/// a partially published entry.
#export_name("registerEntry")
pub fn register_entry(
  base : UInt64,
  pc : UInt64,
  origin : UInt64,
  arg : UInt64,
  remaining : UInt64,
  tier : Int32,
  dense : Bool,
  observe : Bool,
  joined : Bool,
  polls : Bool,
) -> Int32 {
  guard pc - base < 4096UL && pages.get(base) is Some(page) else {
    abort("entry outside registered page")
  }
  let old = page.entries.get(pc)
  if joined && old is None {
    return 0
  }
  unlink(pc)
  if page.image is Some(image) {
    image.discard((pc - base).to_int())
  }
  if page.dense is Some(d) {
    let i = (pc.to_int() >> 6) & 63
    let bit = 1UL << (pc.to_int() & 63)
    let exists = (d.bits[i] & bit) != 0UL
    if dense {
      if !exists {
        d.bits[i] = d.bits[i] | bit
        d.size += 1
      }
      if old is Some(previous) {
        previous.release()
      }
      page.entries.remove(pc)
      page.visits.remove(pc)
      return 0
    }
    if exists {
      d.bits[i] = d.bits[i] & bit.lnot()
      d.size -= 1
    }
  }
  page.visits[pc] = Ref(INSTALLED)
  let slot = match old {
    Some(previous) => previous.slot
    None => allocate()
  }
  let entry : Entry = {
    slot,
    polls,
    origin,
    arg,
    candidate: 0UL,
    stable: None,
    sample: if plan.trace {
      let row = FixedArray::make(14, 0UL)
      if observe {
        row[9] = 1UL
      }
      records.push(row)
      Some(row)
    } else {
      None
    },
    tier: if joined {
      old.unwrap().tier
    } else {
      tier
    },
    remaining: if joined {
      // A join may arm a one-time review for a call now hidden
      // inside the graph. Never restart an existing countdown.
      let previous = old.unwrap()
      if previous.tier == 1 && previous.remaining == 0UL {
        remaining
      } else {
        previous.remaining
      }
    } else {
      remaining
    },
    trial: next_trial(old, joined, tier),
    prefix: None,
    samples_left: if observe {
      STABLE_SAMPLES
    } else {
      -1
    },
  }
  page.entries[pc] = entry
  slot
}

///|
#export_name("boundValue")
pub fn bound_value(base : UInt64, pc : UInt64, origin : Bool) -> UInt64 {
  let e = pages[base].entries[pc]
  if origin {
    e.origin
  } else {
    e.arg
  }
}

///|
#export_name("borrow")
pub fn borrow(base : UInt64, other : UInt64) -> Unit {
  if pages.get(base) is Some(page) {
    if !page.borrowed.contains(other) {
      page.borrowed.push(other)
    }
    page.probed = false
    page.dependencies = true
    page.immutable_at = 0UL
  }
}

///|
#export_name("validatePage")
pub fn validate_page(base : UInt64, epoch : UInt64, mapping : UInt64) -> Unit {
  if pages.get(base) is Some(page) {
    page.epoch = epoch
    page.linked_epoch = epoch
    page.immutable_at = if page.dependencies { 0UL } else { mapping }
    page.probed = page.immutable_at != 0UL
  }
}

///|
#export_name("dropPage")
pub fn drop_page(base : UInt64) -> Unit {
  guard pages.get(base) is Some(page) else { return }
  if selected.val is Some(s) && s.base == base {
    selected.val = None
  }
  for pc, _ in page.visits {
    unlink(pc)
  }
  for _, entry in page.entries {
    entry.release()
  }
  if page.dense is Some(d) {
    for i, bits in d.bits {
      let mut pending = bits
      while pending != 0UL {
        unlink(base + (i * 64 + pending.ctz()).to_uint64())
        pending = pending & (pending - 1UL)
      }
    }
    d.target.release()
  }
  pages.remove(base)
}

///|
#export_name("clearPages")
pub fn clear_pages() -> Unit {
  starts.clear()
  baseline_hints.clear()
  region_edges.clear()
  view.clear()
  selected.val = None
  plan.current = None
  input.val = b""
  clear_links()
  pairs.clear()
  assessed.clear()
  pending.val = false
  edge.fill(0UL)
  timing.start = -1.0
  timing.sampled = -1.0
  ready.clear()
  pages.clear()
  next_slot.val = 1
  free_slots.clear()
  reset_table()
  reset_dispatch()
}

///|
fn Page::evict(self : Page) -> Unit {
  self.image = None
  for pc, cell in self.visits {
    if cell.val != INSTALLED {
      unlink(pc)
    }
  }
  if selected.val is Some(p) && p.base == self.base {
    selected.val = None
  }
}

///|
#export_name("park")
pub fn park() -> Int32 {
  view.clear()
  let mut released = 0
  for _, page in pages {
    if page.image is Some(_) {
      page.evict()
      released += 1
    }
  }
  input.val = b""
  released
}

///|
#export_name("trimCold")
pub fn trim_cold() -> Unit {
  for _, page in pages {
    if page.interpreted {
      page.interpreted = false
    } else if page.image is Some(_) {
      page.evict()
    }
  }
}

///|
#export_name("resident")
pub fn resident(kind : Int32) -> Int32 {
  let mut count = 0
  for _, page in pages {
    if kind is (2 | 3) && page.dense is Some(d) {
      count += d.size
    }
    match kind {
      0 => if page.image is Some(_) { count += 1 }
      1 => if page.image is Some(image) { count += image.operands.length() }
      2 => count += page.visits.length()
      4 => if page.image is Some(image) { count += image.retained }
      _ => count += page.entries.length()
    }
  }
  count
}
