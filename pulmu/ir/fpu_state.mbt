// SPDX-License-Identifier: MIT

///|
fn Step::save_part(
  s : Step,
  ptr : Int32,
  offset : Int32,
  bytes : Int32,
  value : Int32,
) -> Unit {
  s.stores.push({ address: ptr, offset, bytes, value, })
}

///|
/// FXSAVE presents an abridged physical tag byte and eight logical
/// registers. Recover the two-bit classification for each occupied entry
/// when loading the image, using the restored TOP.
fn Step::fx_state(
  s : Step,
  addr : @x86.Address,
  load : Bool,
  wide : Bool,
  long_mode : Bool,
) -> Unit {
  let base = s.address(addr)
  ignore(s.node(TrapIf(s.trim(base, 4), 18)))
  let ptr = s.node(Check(base, 512, false, !load))
  let width = if wide { 8 } else { 4 }
  let count = if long_mode { 32 } else { 16 }
  if load {
    let mxcsr = s.node(Load(ptr, 24, 4))
    ignore(s.node(TrapIf(s.bin(Shr, mxcsr, s.lit(16UL)), 18)))
    s.put(MXCSR, mxcsr)
    s.put(FCW, s.node(Load(ptr, 0, 2)))
    s.put(FSW, s.node(Load(ptr, 2, 2)))
    s.put(FOP, s.node(Load(ptr, 6, 2)))
    s.put(FIP, s.node(Load(ptr, 8, width)))
    s.put(FDP, s.node(Load(ptr, 16, width)))
    let packed = s.node(Load(ptr, 4, 1))
    let top = s.top()
    for i in 0..<8 {
      let sig = s.node(Load(ptr, 32 + 16 * i, 8))
      let hi = s.node(Load(ptr, 40 + 16 * i, 2))
      s.put(ST + 2 * i, sig)
      s.put(ST + 2 * i + 1, hi)
      let pos = s.trim(s.bin(Add, top, s.lit(i.to_uint64())), 3)
      let present = s.trim(s.bin(Shr, packed, pos), 1)
      s.tag(i, s.node(Select(present, s.classify(sig, hi), s.lit(3UL))))
    }
    for i in 0..<count {
      s.put(XMM + i, s.node(Load(ptr, 160 + i * 8, 8)))
    }
    return
  }
  s.save_part(ptr, 0, 2, FCW)
  s.save_part(ptr, 2, 2, FSW)
  let mut tags = s.lit(0UL)
  for i in 0..<8 {
    let tag = s.trim(s.bin(Shr, FTW, s.lit((2 * i).to_uint64())), 2)
    let present = s.bin(Lt, tag, s.lit(3UL))
    tags = s.bin(Or, tags, s.bin(Shl, present, s.lit(i.to_uint64())))
    s.save_part(ptr, 32 + i * 16, 8, ST + 2 * i)
    s.save_part(ptr, 40 + i * 16, 8, ST + 2 * i + 1)
  }
  s.save_part(ptr, 4, 2, tags)
  s.save_part(ptr, 6, 2, FOP)
  s.save_part(ptr, 8, width, FIP)
  s.save_part(ptr, 16, width, FDP)
  if !wide {
    s.save_part(ptr, 12, 4, SEGMENTS + 1)
    s.save_part(ptr, 20, 4, SEGMENTS + 3)
  }
  s.save_part(ptr, 24, 4, MXCSR)
  s.save_part(ptr, 28, 4, s.lit(65535UL))
  for i in 0..<count {
    s.save_part(ptr, 160 + 8 * i, 8, XMM + i)
  }
}

///|
/// FLDENV / FNSTENV and FRSTOR / FNSAVE. The legacy register area
/// follows the 14-byte or 28-byte environment with no register padding.
fn Step::fp_env(
  s : Step,
  addr : @x86.Address,
  load : Bool,
  full : Bool,
  small : Bool,
) -> Unit {
  let stride = if small { 2 } else { 4 }
  let start = stride * 7
  let bytes = start + (if full { 80 } else { 0 })
  let ptr = s.node(Check(s.address(addr), bytes, false, !load))
  if load {
    s.put(FCW, s.node(Load(ptr, 0, 2)))
    s.put(FSW, s.node(Load(ptr, stride, 2)))
    s.put(FTW, s.node(Load(ptr, 2 * stride, 2)))
    s.put(FIP, s.node(Load(ptr, 3 * stride, stride)))
    s.put(FDP, s.node(Load(ptr, 5 * stride, stride)))
    if !small {
      s.put(FOP, s.trim(s.node(Load(ptr, 18, 2)), 11))
    }
  } else {
    for i, slot in [FCW, FSW, FTW] {
      let value = if small {
        slot
      } else {
        s.bin(Or, slot, s.lit(0xffff0000UL))
      }
      s.save_part(ptr, i * stride, stride, value)
    }
    s.save_part(ptr, 3 * stride, stride, FIP)
    s.save_part(ptr, 4 * stride, 2, SEGMENTS + 1)
    s.save_part(ptr, 5 * stride, stride, FDP)
    s.save_part(ptr, 6 * stride, stride, SEGMENTS + 3)
    if !small {
      s.save_part(ptr, 18, 2, FOP)
    }
    if full {
      s.fp_initialize()
    } else {
      s.put(FCW, s.bin(Or, FCW, s.lit(63UL)))
    }
  }
  if full {
    for i in 0..<8 {
      if load {
        s.put(ST + 2 * i, s.node(Load(ptr, start + i * 10, 8)))
        s.put(ST + 2 * i + 1, s.node(Load(ptr, start + 8 + i * 10, 2)))
      } else {
        s.save_part(ptr, start + i * 10, 8, ST + 2 * i)
        s.save_part(ptr, start + 8 + i * 10, 2, ST + 2 * i + 1)
      }
    }
  }
}
