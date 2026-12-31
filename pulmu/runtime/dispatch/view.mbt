// SPDX-License-Identifier: MIT

///|
/// A promotion can be requested before the first instruction, e.g.
/// after process-wide hotness reaches the threshold on another CPU.
/// Report errors from this CPU's decoder even for a worker submission.
#export_name("probeCode")
pub fn probe_code(pc : UInt64) -> Int32 {
  guard selected.val is Some({ image: Some(image), .. }) &&
    pc - image.base < 4096UL else {
    return 1
  }
  let offset = (pc - image.base).to_int()
  ignore(
    @decoder.decode(image.code, offset, image.wide) catch {
      e => return @decoder.reason(e)
    },
  )
  0
}

///|
/// In-process only. Copy the code, signed visit counts and branch
/// destinations into a bounded scalar view. Nothing in the view owns
/// a CPU, an entry handle, a guest mapping or a prepared instruction.
/// A peer contributes its checked code and targets, not its roots.
let view : Array[UInt64] = []

///|
fn Page::export_window(self : Page, image : Snapshot, origin : Bool) -> UInt64 {
  let code = image.code
  let n = code.length()
  view.clear()
  for i = 0; i + 8 <= n; i = i + 8 {
    view.push(code.unsafe_read_uint64_le(i))
  }
  if n % 8 != 0 {
    let mut tail = 0UL
    for i = n - 1; i >= n - n % 8; i = i - 1 {
      tail = (tail << 8) | code[i].to_uint64()
    }
    view.push(tail)
  }
  if origin {
    for pc, cell in self.visits {
      view.push(@profile.visit((pc - self.base).to_int(), cell.val))
    }
  }
  let at = view.length()
  image.history.each_indirect(fn(offset, target) {
    view.push(offset.to_uint64())
    view.push(target)
  })
  // Forward the decoder's precision class, including rejected sites.
  // A synchronous compilation sees the same evidence as page workers.
  let end = view.length()
  if !image.wide && image.x87 is Some(sites) {
    for _, hint in sites {
      view.push(hint.to_uint64())
    }
  }
  @profile.header(
    n,
    image.wide,
    image.history.many_returns(),
    if origin {
      self.visits.length()
    } else {
      0
    },
    (end - at) / 2,
    x87=view.length() - end,
  )
}

///|
/// Only the synchronous compiler asks for neighboring pages. It owns
/// no executable state and cannot change the currently selected page.
/// Check the original epoch on every request for a new window.
#export_name("readProfile")
pub fn read_profile(root : UInt64, pc : UInt64, field : Int32) -> UInt64 {
  if field >= 0 {
    return view[field]
  }
  if field == @profile.CALLER || field == @profile.SWEEP_CALLER {
    return continuation(root, field == @profile.SWEEP_CALLER)
  }
  let base = pc & 0xfffffffffffff000UL
  guard pages.get(root & 0xfffffffffffff000UL) is Some(source) &&
    pages.get(base) is Some(page) &&
    page.epoch == source.epoch &&
    page.image is Some(image) else {
    if field == @profile.OPEN {
      view.clear()
    }
    return 0UL
  }
  if field == @profile.OPEN {
    return page.export_window(image, source.base == base)
  }
  guard field == @profile.FETCH else { return 0UL }
  let mut info = @profile.PRESENT
  if page.jit_candidate(pc) {
    info = info | @profile.CANDIDATE
    if !page.dependencies {
      info = info | @profile.LEAF
    }
  }
  if page.visits.get(pc) is Some(cell) {
    info | cell.val.reinterpret_as_uint().to_uint64()
  } else {
    info
  }
}
