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
/// Many interior entries can describe the same long suffix. Limit
/// cached tapes to one instruction per page byte. The previous tape
/// has been released by finish() before we start preparing another.
/// Keep the profile and the bound operands, each already
/// bounded by the number of distinct entry addresses.
fn Snapshot::release_tapes(self : Snapshot) -> Unit {
  let empty : FixedArray[UInt64] = []
  for group in self.groups {
    if group is Some(g) {
      for item in g {
        if item is Some(block) {
          block.stream = 0UL
          block.words = empty
          block.batch = None
        }
      }
    }
  }
  self.ready.fill(None)
  self.retained = 0
}

///|
fn Snapshot::remember(self : Snapshot, offset : Int32, block : Block) -> Unit {
  if self.retained + block.size.to_int() > 4096 {
    self.release_tapes()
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
