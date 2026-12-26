// SPDX-License-Identifier: MIT

///|
/// One affine value at the entry to a fragment. Root zero is an
/// absolute constant. Every other root denotes a distinct SSA definition,
/// which may well alias a different root at runtime.
#derive(Eq)
priv struct Expression {
  root : UInt64
  offset : UInt64
}

///|
priv struct Cell {
  address : Expression
  width : Int32
  data : Expression
}

///|
/// The incoming memory version is immutable during a fragment. Loads
/// read that version. Stores define the next one in commit order. Only
/// a private contiguous mapping has no external writers or page aliases.
priv struct Memory {
  generation : UInt64
  args : FixedArray[Expression]
  available : Array[Cell]
}

///|
fn Memory::new() -> Memory {
  {
    generation: 0x100000000UL,
    args: FixedArray::makei(@ir.SLOTS, i => {
      root: (i + 1).to_uint64(),
      offset: 0UL,
    }),
    available: [],
  }
}

///|
/// Keep stack adjustments symbolic across pushes, pops and copies.
/// Do not identify relocated code addresses with literal integers.
fn Memory::expression(
  self : Memory,
  v : Values,
  value : Int32,
  disp : UInt64,
) -> Expression {
  let mut id = value
  let mut offset = disp
  while true {
    if v.constant(id) is Some(c) {
      return { root: 0UL, offset: c + offset, }
    }
    if id < @ir.SLOTS {
      let input = self.args[id]
      return { root: input.root, offset: input.offset + offset, }
    }
    match v.nodes[id - @ir.SLOTS] {
      Bin(Add, left, right) if v.constant(right) is Some(y) => {
        offset = offset + y
        id = left
      }
      Bin(Sub, left, right) if v.constant(right) is Some(y) => {
        offset = offset - y
        id = left
      }
      _ => break
    }
  }
  { root: self.generation + id.to_uint64(), offset, }
}

///|
fn Memory::address(
  self : Memory,
  v : Values,
  ptr : Int32,
  offset : Int32,
) -> Expression? {
  guard ptr >= @ir.SLOTS && v.nodes[ptr - @ir.SLOTS] is Check(a, _, _, _) else {
    return None
  }
  Some(self.expression(v, a, offset.to_uint64()))
}

///|
/// Mapped intervals are short and may straddle unsigned zero when
/// expressed relative to a register. Check the distance both ways.
fn Cell::disjoint(self : Cell, other : Cell) -> Bool {
  self.address.root == other.address.root &&
  other.address.offset - self.address.offset >= self.width.to_uint64() &&
  self.address.offset - other.address.offset >= other.width.to_uint64()
}

///|
/// A version may be reused only if its defining value is still
/// available in an incoming register or as a literal. Preserve any
/// alignment trap and any wider check that protects another access.
fn Memory::forward(
  self : Memory,
  v : Values,
  ptr : Int32,
  off : Int32,
  width : Int32,
  redundant : Map[Int32, Bool],
) -> Int32? {
  guard self.address(v, ptr, off) is Some(at) else { return None }
  for cell in self.available {
    let delta = at.offset - cell.address.offset
    if at.root != cell.address.root ||
      cell.width < width ||
      delta > (cell.width - width).to_uint64() {
      continue
    }
    let mut source = -1
    if cell.data.root == 0UL {
      source = v.add(Literal(cell.data.offset))
    } else {
      for i, arg in self.args {
        if arg == cell.data {
          source = i
          break
        }
      }
    }
    if source < 0 {
      continue
    }
    if off == 0 &&
      v.nodes[ptr - @ir.SLOTS] is Check(_, n, false, false) &&
      n == width {
      redundant[ptr] = true
    }
    if delta != 0UL {
      source = v.binary(Shr, source, v.add(Literal(delta * 8UL)))
    }
    return Some(v.binary(And, source, v.add(Literal(@ir.mask(width * 8)))))
  }
  None
}

///|
fn Memory::commit(
  self : Memory,
  v : Values,
  writes : Array[(Int32, Int32)],
  stores : Array[@ir.Store],
) -> Memory {
  let args = self.args.copy()
  for (slot, id) in writes {
    args[slot] = self.expression(v, id, 0UL)
  }
  let mut available = self.available.copy()
  for i, node in v.nodes {
    if node is Load(ptr, off, width) &&
      self.address(v, ptr, off) is Some(address) {
      let data = self.expression(v, @ir.SLOTS + i, 0UL)
      available.push({ address, width, data, })
    }
  }
  for store in stores {
    guard self.address(v, store.address, store.offset) is Some(address) else {
      available.clear()
      continue
    }
    let mask = @ir.mask(store.bytes * 8)
    let mut id = store.value
    // Stores truncate their source. A prior AND need not exist in
    // a register when the original low bits are still available.
    if id >= @ir.SLOTS &&
      v.nodes[id - @ir.SLOTS] is Bin(And, x, m) &&
      v.constant(m) is Some(k) &&
      (k & mask) == mask {
      id = x
    }
    let next : Cell = {
      address,
      width: store.bytes,
      data: self.expression(v, id, 0UL),
    }
    available = available.filter(cell => cell.disjoint(next))
    available.push(next)
  }
  // A later literal definition is still available without a register.
  available = available.filter(cell => {
    cell.data.root == 0UL || args.contains(cell.data)
  })
  { generation: self.generation + 0x100000000UL, args, available, }
}
