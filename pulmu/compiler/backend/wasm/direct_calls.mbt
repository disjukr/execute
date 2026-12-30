// SPDX-License-Identifier: MIT

///|
/// A callee has one ordinary entry. Each pair of extra functions
/// implements a calling block and its decoded continuation. All use
/// the same relocation origin, memory and epoch. Direct edges only
/// connect the caller to its callee and to its own continuation.
pub struct CallGroup {
  priv mode : Int32
  priv count : Bool
  priv members : Array[@cfg.Block]
  priv pieces : Array[Code]
  priv links : Array[(Int32, Int32, Int32)]
  priv mut current : Int32
}

///|
pub fn CallGroup::new(
  mode : Int32,
  members : Array[@cfg.Block],
  count~ : Bool = false,
) -> CallGroup {
  { mode, count, members, pieces: [], links: [], current: -1, }
}

///|
/// Transfer only after a normal boundary. All memory effects, including
/// the guest return word, have committed. On any other exit the caller
/// returns the exact total and leaves the live PC and fault untouched.
fn Code::group_edge(
  c : Code,
  group : CallGroup,
  target : UInt64,
  destination : Int32,
) -> Unit {
  c.raw(b"\x02\x40")
  c.get(FUEL)
  c.raw(b"\x50\x0d\x00")
  c.get(FRAME)
  c.mem(0x29, 3, @ir.SLOTS * 8)
  c.lit(1UL)
  c.raw(b"\x52\x0d\x00")
  c.get(FRAME)
  c.mem(0x29, 3, @ir.PC * 8)
  c.address(target)
  c.raw(b"\x52\x0d\x00")
  c.raw(b"\x23\x00\xfe\x11\x03\x00")
  c.get(EPOCH)
  c.raw(b"\x52\x0d\x00")
  if group.count {
    // One pair of counters per caller. A validated crossing is a
    // dispatch avoided, even if the next entry exhausts its budget.
    let index = c.imported_globals() +
      group.current +
      (destination >= 0).to_int()
    c.with_index(0x23, index)
    c.lit(1UL)
    c.op(0x7c)
    c.with_index(0x24, index)
  }
  c.get(FRAME)
  c.lit(0UL)
  c.mem(0x37, 3, @ir.SLOTS * 8)
  c.get(FUEL)
  c.get(FRAME)
  c.get(ORIGIN)
  c.get(EPOCH)
  c.lit(0UL)
  c.get(FUEL)
  c.op(0x10)
  group.links.push((group.current, c.bytes.length(), destination))
  c.op(0)
  c.op(0x7d)
  c.set(FUEL)
}

///|
fn Code::group_call(c : Code, group : CallGroup) -> Unit {
  let i = group.current
  guard group.mode >= 2 && i >= 0 && (i & 1) == 0 else { return }
  let caller = group.members[i]
  let site = caller.steps[caller.steps.length() - 1]
  let target = @cfg.fixed_target(site).unwrap()
  c.group_edge(group, target, -1)
  if group.mode >= 3 {
    c.group_edge(group, site.next, i + 1)
    c.op(0x0b)
  }
  c.op(0x0b)
}

///|
/// Resolve imports and helper references once for the whole module.
/// Each member still has independent compact locals and its own exit.
/// Local call indices follow the shared helpers, so no generated
/// instruction needs to be scanned or decoded during assembly.
fn CallGroup::merge_code(group : CallGroup, main : Code) -> Unit {
  for piece in group.pieces {
    let base = main.bytes.length()
    fn append(out : Array[Int32], entries : Array[Int32]) -> Unit {
      for at in entries {
        out.push(base + at)
      }
    }
    main.fp = main.fp || piece.fp
    append(main.assists, piece.assists)
    append(main.lock_calls, piece.lock_calls)
    append(main.take_calls, piece.take_calls)
    append(main.drop_calls, piece.drop_calls)
    append(main.batch_calls, piece.batch_calls)
    append(main.split_calls, piece.split_calls)
    append(main.read_calls, piece.read_calls)
    append(main.version_calls, piece.version_calls)
    append(main.probe_calls, piece.probe_calls)
    append(main.lease_calls, piece.lease_calls)
    for (offset, index, retry) in piece.move_calls {
      main.move_calls.push((base + offset, index, retry))
    }
    main.bytes.append(piece.bytes)
  }
}

///|
/// Arbitrary external entries continue to use the normal five-word
/// ABI. The only label routing is here. The actual call and return
/// edges above have a statically known Wasm function index.
fn CallGroup::entry(
  group : CallGroup,
  relocate : (UInt64, Bool),
  callee : Int32,
  first : Int32,
) -> Code {
  let code = Code::new()
  let (base, wide) = relocate
  fn invoke(index : Int32) -> Unit {
    for i in 0..<5 {
      code.get(i)
    }
    code.with_index(0x10, index)
  }
  code.raw(b"\x01\x01\x7e")
  // Compiler workers may probe a new entry with a zero budget.
  code.get(BUDGET)
  code.raw(b"\x50\x04\x40\x42\x00\x0f\x0b")
  code.get(FRAME)
  code.mem(0x29, 3, @ir.PC * 8)
  code.get(BASE)
  code.op(0x7d)
  if !wide {
    code.raw(b"\xa7\xad")
  }
  code.set(5)
  for i, block in group.members {
    code.get(5)
    let delta = block.pc - base
    code.lit(if wide { delta } else { delta & 0xffffffffUL })
    code.raw(b"\x51\x04\x40")
    invoke(first + i)
    code.raw(b"\x0f\x0b")
  }
  invoke(callee)
  code.op(0x0b)
  code
}
