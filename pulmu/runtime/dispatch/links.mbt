// SPDX-License-Identifier: MIT

///|
const LINK_COUNT = 16384

///|
/// PC, validated epoch, immutable mapping, origin, argument, descriptor.
/// The dispatch loop needs no managed references on a compiled hit.
/// A low word of zero is empty and 0xffffffff is a Tier 0 revisit.
const LINE = 6

///|
let links : FixedArray[UInt64] = FixedArray::make(LINK_COUNT * LINE, 0UL)

///|
let targets : FixedArray[Entry?] = FixedArray::make(LINK_COUNT, None)

///|
let warm : FixedArray[Page?] = FixedArray::make(LINK_COUNT, None)

///|
let warmup : Ref[Int32] = Ref(-1)

///|
extern "wasm" fn code_current(base : UInt64, epoch : UInt64) -> Bool = "env" "codeCurrent"

///|
fn link_index(pc : UInt64) -> Int32 {
  let mix = (pc ^ (pc >> 28)).to_int()
  (mix ^ (mix >> 14)) & (LINK_COUNT - 1)
}

///|
fn unlink(pc : UInt64) -> Unit {
  let slot = link_index(pc)
  let i = slot * LINE
  if links[i] == pc {
    links[i + 5] = 0UL
    targets[slot] = None
    warm[slot] = None
  }
}

///|
fn clear_links() -> Unit {
  links.fill(0UL)
  targets.fill(None)
  warm.fill(None)
  warmup.val = -1
}

///|
#export_name("linkBase")
pub fn link_base() -> Int32 {
  @frame.words_pointer(links)
}

///|
/// The mapping read lease pins the complete fetch window, including
/// the suffix and all pages inlined into the selected entry.
fn Page::immutable(self : Page) -> Bool {
  guard code_current(self.base, self.epoch) else { return false }
  if self.dependencies {
    guard !self.borrowed.is_empty() else { return false }
    for other in self.borrowed {
      guard code_current(other, self.epoch) else { return false }
    }
  }
  true
}

///|
/// The first visit at a new epoch has a valid snapshot but not
/// necessarily a proof that another CPU cannot write to it.
fn Page::probe(self : Page, mapping : UInt64) -> Unit {
  self.probed = true
  if mapping != 0UL && self.immutable() {
    self.immutable_at = mapping
  }
}

///|
fn Page::validate(self : Page, epoch : UInt64, mapping : UInt64) -> Bool {
  if mapping != 0UL && self.immutable_at == mapping {
    self.linked_epoch = epoch
  } else if self.linked_epoch != epoch {
    guard self.immutable() else { return false }
    self.linked_epoch = epoch
    self.immutable_at = mapping
    self.probed = true
  } else if !self.probed && shared_code() {
    self.probe(mapping)
  }
  true
}

///|
fn Entry::descriptor(self : Entry, fixed : UInt64) -> UInt64 {
  let window = self.trial is Some(t) && t.windows && t.left > 0
  let trial = (self.remaining != 0UL || self.tier == 2) &&
    self.trial is Some(t) &&
    !t.windows &&
    t.left > 0
  let account = plan.trace || self.remaining != 0UL || trial
  let timed = trial || timing.timer is Some(_) || plan.trace
  // A completed accounting or timing period can leave this PC in
  // the same link for millions of calls. Keep its original mapping
  // proof and use the same polling rule as on a fresh cache hit.
  let fast = !account &&
    !timed &&
    !window &&
    (self.polls || fixed != 0UL || !shared_code())
  self.slot.to_uint64() |
  (self.tier.to_uint64() << 32) |
  (account.to_uint64() << 40) |
  ((self.samples_left >= 0).to_uint64() << 41) |
  (timed.to_uint64() << 42) |
  // Bit 3 in the dispatch flag byte permits chargeShort.
  ((self.remaining != 0UL && !plan.trace && !trial).to_uint64() << 43) |
  (self.polls.to_uint64() << 44) |
  (fast.to_uint64() << 45) |
  (window.to_uint64() << 46) |
  ((self.tier == 2 && timing.restart_paths).to_uint64() << 47)
}

///|
fn Entry::refresh(self : Entry, slot : Int32) -> Unit {
  let i = slot * LINE
  links[i + 5] = self.descriptor(links[i + 2])
}

///|
#export_name("refill")
pub fn refill(pc : UInt64, epoch : UInt64, mapping : UInt64) -> Int32 {
  if plan.trace {
    counters[4] += 1UL
  }
  guard pages.get(pc & 0xfffffffffffff000UL) is Some(page) &&
    page.validate(epoch, mapping) else {
    return 0
  }
  let slot = link_index(pc)
  let i = slot * LINE
  if page.lookup(pc) is Some(entry) {
    targets[slot] = Some(entry)
    warm[slot] = None
    links[i + 3] = entry.origin
    links[i + 4] = entry.arg
    links[i + 5] = entry.descriptor(page.immutable_at)
  } else {
    guard warmup.val >= 0 &&
      page.image is Some(_) &&
      page.visits.get(pc) is Some(cell) &&
      cell.val != 0 &&
      cell.val != INSTALLED else {
      return 0
    }
    targets[slot] = None
    warm[slot] = Some(page)
    links[i + 3] = page.base
    links[i + 4] = 0UL
    links[i + 5] = 0xffffffffUL
  }
  links[i] = pc
  links[i + 1] = epoch
  links[i + 2] = page.immutable_at
  links[i + 5].to_int()
}

///|
#export_name("inspectLink")
pub fn inspect_link(pc : UInt64, field : Int32) -> UInt64 {
  let i = link_index(pc) * LINE
  if links[i] == pc && links[i + 5] != 0UL {
    links[i + field]
  } else {
    0UL
  }
}
