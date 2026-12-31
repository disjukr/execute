// SPDX-License-Identifier: MIT

///|
/// A private discovery plan exists for one synchronous compilation.
/// Images and visit counters are owned by the compiler. The only way
/// to look outside this window is the checked, read-only query.
pub struct Discovery {
  image : @ir.Image
  observed : Map[UInt64, Ref[Int32]]
  x87 : Map[UInt64, Int32]
  continuation : UInt64?
  neighbor : ((UInt64) -> @ir.Image?)?
  leaf : ((UInt64) -> @ir.Image?)?
}

///|
priv struct Reader {
  root : UInt64
  query : (UInt64, UInt64, Int32) -> UInt64
  windows : Map[UInt64, @ir.Image]
  visits : Map[UInt64, Ref[Int32]]
  x87 : Map[UInt64, Int32]
}

///|
fn Reader::open(self : Reader, pc : UInt64) -> @ir.Image? {
  let base = pc & 0xfffffffffffff000UL
  if self.windows.get(base) is Some(image) {
    return Some(image)
  }
  let read = self.query
  let meta = read(self.root, pc, @profile.OPEN)
  guard meta != 0UL else { return None }
  let length = meta.to_int() & 16383
  let counts = (meta >> 16).to_int() & 65535
  let edges = (meta >> 32).to_int() & 65535
  let sites = (meta >> 48).to_int()
  guard length <= 4110 && counts <= 4096 && edges <= 8192 && sites <= 4096 else {
    abort("invalid compilation window")
  }
  let code : FixedArray[Byte] = FixedArray::make((length + 7) & -8, 0)
  let mut pos = 0
  while pos * 8 < length {
    code.unsafe_write_uint64_le(pos * 8, read(self.root, pc, pos))
    pos += 1
  }
  let image = @ir.Image::new(
    Bytes::from_array(code[:length]),
    base,
    long_mode=(meta & @profile.WIDE) != 0UL,
  )
  if (meta & @profile.RETURNS) != 0UL {
    image.observations.track_returns(many=true)
  }
  for _ in 0..<counts {
    let word = read(self.root, pc, pos)
    self.visits[base + (word >> 32)] = Ref(word.to_int())
    pos += 1
  }
  for _ in 0..<edges {
    let source = read(self.root, pc, pos)
    let target = read(self.root, pc, pos + 1)
    image.observe_indirect(base + source, target)
    pos += 2
  }
  for _ in 0..<sites {
    let hint = read(self.root, pc, pos).to_int()
    let site = base + (hint & 4095).to_uint64()
    self.x87[site] = self.x87.get(site).unwrap_or(0) | hint
    pos += 1
  }
  self.windows[base] = image
  Some(image)
}

///|
/// Only the origin contributes roots. Each cross-page edge must have
/// fresh evidence, even after another target on its page was admitted.
pub fn discover(
  entries : Array[UInt64],
  query : (UInt64, UInt64, Int32) -> UInt64,
  across~ : Bool,
  regroup~ : Bool,
) -> Discovery {
  let root = entries[0]
  let reader : Reader = { root, query, windows: {}, visits: {}, x87: {}, }
  let image = reader.open(root).unwrap()
  let plan : Discovery = {
    image,
    observed: reader.visits,
    x87: reader.x87,
    continuation: None,
    neighbor: None,
    leaf: None,
  }
  if regroup {
    let roots = Map([])
    for pc in entries {
      roots[pc] = true
    }
    return {
      ..plan,
      observed: {},
      neighbor: Some(fn(pc) {
        if roots.contains(pc) {
          reader.open(pc)
        } else {
          None
        }
      }),
    }
  }
  guard across && entries.length() == 1 else { return plan }
  let heat = if reader.visits.get(root) is Some(v) { v.val } else { 0 }
  let sweep = heat == 1 && image.observations.first_sweep(reader.visits)
  for other, cell in reader.visits {
    if other != root && (sweep || @profile.warmed_together(cell.val, heat)) {
      entries.push(other)
    }
  }
  let at = query(
    root,
    root,
    if sweep {
      @profile.SWEEP_CALLER
    } else {
      @profile.CALLER
    },
  )
  let continuation = if at != root { Some(at) } else { None }
  let peers = Map([])
  let mut rejoin = None
  fn neighbor(pc : UInt64) -> @ir.Image? {
    let info = query(root, pc, @profile.FETCH)
    guard (info & @profile.PRESENT) != 0UL else { return None }
    let base = pc & 0xfffffffffffff000UL
    let visits = info.to_int()
    // Returning to an already compiled caller needs direct evidence of
    // the reverse transition. Merely sharing a generation is insufficient.
    if (continuation == Some(pc) || rejoin == Some(base)) &&
      visits < 0 &&
      (info & @profile.CANDIDATE) != 0UL {
      peers[base] = true
      rejoin = Some(base)
      return reader.open(pc)
    }
    if visits >= 2 &&
      visits >= (if peers.contains(base) { heat / 2 } else { heat - 1 }) &&
      visits <= heat {
      peers[base] = true
      return reader.open(pc)
    }
    None
  }
  fn leaf(pc : UInt64) -> @ir.Image? {
    if (query(root, pc, @profile.FETCH) & @profile.LEAF) != 0UL {
      reader.open(pc)
    } else {
      None
    }
  }
  { ..plan, continuation, neighbor: Some(neighbor), leaf: Some(leaf), }
}
