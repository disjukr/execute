// SPDX-License-Identifier: MIT

///|
/// Private to the current Wasm instance. One cold body is sufficient
/// for every local recovery tag in a function. Only already computed
/// operands go across this edge. No guest memory access can fault.
priv struct FlagHelper {
  owner : Int32
  offset : Int32
  captures : Int32
  body : Code
}

///|
/// Ordinary outputs are published first. The repair may overwrite
/// only bits without a live result or a private argument to publish.
/// A returned tag owned by the caller bypasses this code entirely.
fn Code::flag_helper(c : Code, group : CallGroup) -> (Int32, Int32, Code)? {
  guard group.requested >= 16 && c.recipes is Some(cases) && !cases.is_empty() else {
    return None
  }
  let mut captures = 0
  for program in cases {
    for (slot, _) in program.writes {
      if c.forwarded(slot) {
        return None
      }
    }
    for node in program.nodes {
      match node {
        Parameter(id) => captures = captures.max(id + 1)
        CodeAddress(_) => return None
        _ => ()
      }
    }
  }
  let repair = Code::new(compact=true)
  repair.next_local = 2 + captures
  // Physical parameters 0 and 1 are frame and local recipe tag.
  // Map only the capture numbers present in this helper.
  repair.get(1)
  repair.set(FLAG_TAG)
  for i in 0..<captures {
    repair.with_index(0x20, i + 2)
    repair.set(FLAG_COPY + i)
  }
  repair.sparse = Some(FixedArray::make(@ir.SLOTS, 1))
  repair.recipes = Some(cases)
  repair.recover_flags()
  let body = Code::new()
  body.op(1)
  body.uint(repair.next_local - (2 + captures))
  body.op(0x7e)
  body.bytes.append(repair.bytes)
  body.op(0x0b)
  c.recipes = None
  Some((cases.length(), captures, body))
}

///|
fn Code::publish_flags(
  c : Code,
  group : CallGroup,
  count : Int32,
  captures : Int32,
  body : Code,
) -> Unit {
  // The unsigned range test rejects the original frame, the eager
  // sentinel and every caller-owned tag in one comparison.
  let base = c.return_tags()
  c.get(FLAG_TAG)
  c.lit((base + 1).to_uint64())
  c.op(0x7d)
  c.lit(count.to_uint64())
  c.raw(b"\x54\x04\x40")
  c.get(FRAME)
  c.get(FLAG_TAG)
  if base > 0 {
    c.lit(base.to_uint64())
    c.op(0x7d)
  }
  for i in 0..<captures {
    c.get(FLAG_COPY + i)
  }
  c.op(0x10)
  group.repairs.push({
    owner: group.current,
    offset: c.bytes.length(),
    captures,
    body,
  })
  c.raw(b"\x00\x0b")
}

///|
/// Extra helper bodies precede the private endpoints. Keep their
/// relocation slots relative to the owner until the callee is closed.
fn FlagHelper::install(
  helper : FlagHelper,
  group : CallGroup,
  main : Code,
  main_end : Int32,
  index : Int32,
) -> Unit {
  let mut start = 0
  if helper.owner >= 0 {
    start = main_end
    for i in 0..<helper.owner {
      start += group.pieces[i].bytes.length()
    }
  }
  main.bytes[start + helper.offset] = index.to_byte()
}
