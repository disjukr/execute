// SPDX-License-Identifier: MIT

///|
/// Mix the page's two offset fields so equally aligned targets can
/// coexist. The fast path may pass a full PC before its page check.
#inline
fn ready_slot(address : Int32) -> Int32 {
  (address ^ ((address & 4095) >> 8)) & 255
}

///|
/// Each snapshot has its own immutable code window and private prepared
/// blocks. A suffix of at most 14 bytes can finish the last instruction.
/// No instruction can *start* in that suffix.
priv struct Snapshot {
  base : UInt64
  code : Bytes
  wide : Bool
  history : @ir.Observations
  groups : FixedArray[FixedArray[Block?]?]
  // Only single-trip streams whose exits need no further samples.
  // Snapshot ownership bounds the references and keeps them acyclic.
  ready : FixedArray[Block?]
  mut retained : Int32
  mut retries : FixedArray[Block?]?
  mut hand : Int32
  mut x87 : Map[Int32, Int32]?
  operands : Map[Int32, FixedArray[UInt64]]
}

///|
priv struct Page {
  base : UInt64
  mut epoch : UInt64
  mut image : Snapshot?
  visits : Map[UInt64, Ref[Int32]]
  entries : Map[UInt64, Entry]
  mut dense : Dense?
  mut linked_epoch : UInt64
  mut immutable_at : UInt64
  mut probed : Bool
  mut dependencies : Bool
  borrowed : Array[UInt64]
  mut interpreted : Bool
  mut has_exit : Bool
  mut exit_pc : UInt64
}

///|
let pages : Map[UInt64, Page] = Map([])

///|
let selected : Ref[Page?] = Ref(None)

///|
fn ensure_page(base : UInt64, epoch : UInt64) -> Page {
  if pages.get(base) is Some(p) {
    return p
  }
  let p : Page = {
    base,
    epoch,
    image: None,
    visits: {},
    entries: {},
    dense: None,
    linked_epoch: epoch,
    immutable_at: 0UL,
    probed: false,
    dependencies: false,
    borrowed: [],
    interpreted: false,
    has_exit: false,
    exit_pc: 0UL,
  }
  pages[base] = p
  p
}

///|
#export_name("keepPage")
pub fn keep_page(
  base : UInt64,
  epoch : UInt64,
  wide : Bool,
  track : Bool,
) -> Unit {
  guard (base & 4095UL) == 0UL && input.val.length() <= 4110 else {
    abort("invalid code window")
  }
  let page = ensure_page(base, epoch)
  if page.epoch != epoch {
    page.probed = false
    page.immutable_at = 0UL
  }
  page.epoch = epoch
  page.linked_epoch = epoch
  let history = @ir.Observations::new(base)
  if track && wide {
    history.track_returns()
  }
  page.image = Some({
    base,
    code: input.val,
    wide,
    history,
    groups: FixedArray::make(32, None),
    ready: FixedArray::make(256, None),
    retained: 0,
    retries: None,
    hand: 0,
    x87: None,
    operands: {},
  })
  input.val = b""
  selected.val = Some(page)
}

///|
#export_name("selectPage")
pub fn select_page(base : UInt64) -> Bool {
  if pages.get(base) is Some(p) && p.image is Some(_) {
    selected.val = Some(p)
    return true
  }
  false
}

///|
#inline
fn Snapshot::block(self : Snapshot, offset : Int32) -> Block? {
  if offset >= 0 && offset < 4096 && self.groups[offset >> 7] is Some(group) {
    group[offset & 127]
  } else {
    None
  }
}

///|
/// Two offsets can hash to the same ready slot. Evict only its owner.
fn Snapshot::forget_ready(self : Snapshot, pc : UInt64) -> Unit {
  let slot = ready_slot(pc.to_int())
  if self.ready[slot] is Some(block) && block.pc == pc {
    self.ready[slot] = None
  }
}

///|
/// A budget tail or guard retry never updates normal entry counts or
/// profiles. Keep a few decoded tails under the same instruction cap,
/// with lower priority than any ordinary warmup tape.
fn retry_index(pc : UInt64) -> Int32 {
  let i = pc.to_int()
  (i ^ (i >> 4) ^ (i >> 8)) & 7
}

///|
fn Snapshot::retry_at(self : Snapshot, pc : UInt64) -> Block? {
  if self.retries is Some(slots) &&
    slots[retry_index(pc)] is Some(block) &&
    block.pc == pc {
    Some(block)
  } else {
    None
  }
}

///|
fn Snapshot::remember_retry(self : Snapshot, block : Block) -> Unit {
  let n = block.size.to_int()
  guard n <= 128 && self.retained + n <= 4096 else { return }
  let slots = match self.retries {
    Some(a) => a
    None => {
      let a = FixedArray::make(8, None)
      self.retries = Some(a)
      a
    }
  }
  let slot = retry_index(block.pc)
  if slots[slot] is Some(prior) {
    self.retained -= prior.size.to_int()
  }
  slots[slot] = Some(block)
  self.retained += n
}

///|
/// Overlapping entries can retain many copies of a suffix. Reclaim
/// single-use tapes first, then short-lived ones and finally even
/// pending or frequently executed tapes if a long suffix needs them.
/// Visit cells, branch histories and bound operands stay live. The
/// last borrowed stream has already been released by finish().
fn Snapshot::make_room(self : Snapshot, size : Int32) -> Unit {
  let empty : FixedArray[UInt64] = []
  let limit = 4096 - size
  if self.retries is Some(slots) {
    for item in slots {
      if item is Some(block) {
        self.retained -= block.size.to_int()
      }
    }
    self.retries = None
    if self.retained <= limit {
      return
    }
  }
  // Reclaim a little slack on the cold pass. Only reclaim hot tapes
  // when necessary. Rotate among allocated groups without a hit cost.
  for pass in 0..<3 {
    let goal = if pass == 0 { limit.min(3584) } else { limit }
    for _ in 0..<32 {
      let index = self.hand
      self.hand = (index + 1) & 31
      guard self.groups[index] is Some(group) else { continue }
      for item in group {
        guard item is Some(b) && b.words.length() != 0 else { continue }
        let visits = b.count.val
        if pass < 2 &&
          (
            visits == COMPILING ||
            visits >= (if pass == 0 { 2 } else { PREPARE_AFTER })
          ) {
          continue
        }
        self.forget_ready(b.pc)
        self.retained -= b.size.to_int()
        b.stream = 0UL
        b.words = empty
        b.batch = None
        if self.retained <= goal {
          return
        }
      }
    }
    if self.retained <= limit {
      return
    }
  }
}

///|
fn Snapshot::remember(self : Snapshot, offset : Int32, block : Block) -> Unit {
  if self.retained + block.size.to_int() > 4096 {
    self.make_room(block.size.to_int())
  }
  self.retained += block.size.to_int()
  let slot = offset >> 7
  let group = match self.groups[slot] {
    Some(group) => group
    None => {
      let group = FixedArray::make(128, None)
      self.groups[slot] = Some(group)
      group
    }
  }
  if group[offset & 127] is Some(prior) {
    block.check_at = prior.check_at
    block.trips = prior.trips
    block.samples = prior.samples
    block.taken = prior.taken
  }
  group[offset & 127] = Some(block)
}
