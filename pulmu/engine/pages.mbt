// SPDX-License-Identifier: MIT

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
  programs : Map[Int32, FixedArray[UInt64]]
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
  mut exit_pc : UInt64?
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
    exit_pc: None,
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
    programs: {},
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
fn Snapshot::block(self : Snapshot, offset : Int32) -> Block? {
  if offset >= 0 && offset < 4096 && self.groups[offset >> 7] is Some(group) {
    group[offset & 127]
  } else {
    None
  }
}

///|
fn Snapshot::remember(self : Snapshot, offset : Int32, block : Block) -> Unit {
  let slot = offset >> 7
  let group = match self.groups[slot] {
    Some(group) => group
    None => {
      let group = FixedArray::make(128, None)
      self.groups[slot] = Some(group)
      group
    }
  }
  group[offset & 127] = Some(block)
}

///|
/// A split or grouped access can enter here after a fast check failed
/// before any side effect. Lower only that original guest instruction.
/// A general operation already owns this program from block preparation.
#export_name("general")
pub fn general(frame : UInt64, pc : UInt64) -> UInt64 {
  let image = selected.val.unwrap().image.unwrap()
  let offset = (pc - image.base).to_int()
  let program = match image.programs.get(offset) {
    Some(program) => program
    None => {
      let ins = decode(image.code, offset, image.wide) catch {
        e => return decode_error(e).to_uint64() << 1
      }
      let program = @micro.prepare(@ir.lift(ins, pc, long_mode=image.wide))
      image.programs[offset] = program
      program
    }
  }
  let result = run_program(frame, program)
  if plan.trace {
    direct[2] += result & 1UL
    counters[19] += 1UL
  }
  result
}
