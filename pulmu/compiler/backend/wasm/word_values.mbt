// SPDX-License-Identifier: MIT

///|
/// Physical locals are private to one Wasm function. Logical IR values
/// are valid for just the specialized instruction being emitted.
/// Reuse the same bank even when node numbers vary between instructions.
priv struct TypedLocals {
  words : Array[Int32]
  mut active : WordStep?
  mut word_ops : Int32
  mut folded_words : Int32
  mut stack_uses : Int32
  mut saved_loads : Int32
  mut reduced : (Int32, Int32, Int32)?
  reals : Bool
  mut graph : LeafTypes?
  mut real_loads : Int32
  mut real_ops : Int32
  mut real_bits : Int32
  mut real_stores : Int32
}

///|
fn TypedLocals::new(reals~ : Bool) -> TypedLocals {
  {
    words: [],
    active: None,
    word_ops: 0,
    folded_words: 0,
    stack_uses: 0,
    saved_loads: 0,
    reduced: None,
    reals,
    graph: None,
    real_loads: 0,
    real_ops: 0,
    real_bits: 0,
    real_stores: 0,
  }
}

///|
fn Code::typed_slot(c : Code, kind : Int32) -> Int32 {
  let id = c.next_local
  match c.typed_layout {
    Some(layout) => layout.push((id, kind))
    None => c.typed_layout = Some([(id, kind)])
  }
  c.next_local += 1
  id
}

///|
priv struct WordStep {
  nodes : Array[@ir.Node]
  uses : FixedArray[Int32]
  plan : @optimize.WordPlan
  locations : FixedArray[Int32]
  mut count : Int32
}

///|
fn TypedLocals::start(
  temps : TypedLocals,
  s : @ir.Step,
  uses : FixedArray[Int32],
  widths : @optimize.WordPlan?,
) -> Unit {
  guard !s.nodes.any(node => node is (SkipIfZero(_, _) | CommitIf(_, _))) &&
    (match widths {
      Some(_) => widths
      None => @optimize.word_plan(s)
    })
    is Some(plan) else {
    return
  }
  temps.active = Some({
    nodes: s.nodes,
    uses,
    plan,
    locations: FixedArray::make(s.nodes.length(), -1),
    count: 0,
  })
}

///|
/// Use the narrow representation only if its extension recovers the
/// entire value. A shared intermediate that might carry out of bit 31
/// must still support an ordinary i64 read for flags and side exits.
fn Code::save_word(c : Code, i : Int32) -> Bool {
  guard c.typed is Some(temps) &&
    temps.active is Some(s) &&
    s.plan.low[i] &&
    s.plan.full[i] &&
    s.count < 24 else {
    return false
  }
  c.word_node(temps, s, i)
  if s.count == temps.words.length() {
    temps.words.push(c.typed_slot(0x7f))
  }
  let slot = temps.words[s.count]
  s.count += 1
  s.locations[i] = slot
  c.with_index(0x21, slot)
  true
}

///|
fn Code::read_word(
  c : Code,
  temps : TypedLocals,
  s : WordStep,
  i : Int32,
) -> Bool {
  if s.locations[i] >= 0 {
    c.with_index(0x20, s.locations[i])
  } else if s.uses[i] == 1 && s.plan.low[i] && s.plan.full[i] {
    c.word_node(temps, s, i)
  } else {
    return false
  }
  c.op(0xad)
  true
}

///|
/// Here the consumer needs only the low dword. A single-use input to
/// a mask need not itself fit in that width. Never re-evaluate a load,
/// a helper, a relocation or any other ordered operation.
fn Code::low_value(
  c : Code,
  temps : TypedLocals,
  s : WordStep,
  id : Int32,
) -> Unit {
  if id >= @ir.SLOTS {
    let i = id - @ir.SLOTS
    if s.nodes[i] is Literal(n) {
      c.op(0x41)
      return c.signed(n.to_int().to_int64())
    }
    if s.locations[i] >= 0 {
      return c.with_index(0x20, s.locations[i])
    }
    if s.uses[i] == 1 && s.plan.low[i] {
      return c.word_node(temps, s, i)
    }
  }
  c.value(id)
  c.op(0xa7)
}

///|
fn Code::word_node(
  c : Code,
  temps : TypedLocals,
  s : WordStep,
  index : Int32,
) -> Unit {
  let node = s.nodes[index]
  fn push(id : Int32) -> Unit {
    c.low_value(temps, s, id)
  }
  fn bit(pos : Int32) -> Unit {
    if pos != 0 {
      c.op(0x41)
      c.op(pos)
      c.op(0x76)
    }
    if pos != 31 {
      c.raw(b"\x41\x01\x71")
    }
  }
  if s.plan.replace is Some(map) && map.get(index) is Some(value) {
    temps.folded_words += 1
    match value {
      Known(n) => {
        c.op(0x41)
        return c.signed(n.to_int().to_int64())
      }
      Forward(id) => return push(id)
    }
  }
  temps.word_ops += 1
  match node {
    Bin(op, a, b) => {
      push(a)
      if b >= @ir.SLOTS && s.nodes[b - @ir.SLOTS] is Literal(n) {
        if (n == 0UL && op is (Add | Sub | Xor | Or | Shr | Sar | Shl)) ||
          (op == And && n.to_int() == -1) {
          return
        }
        if op == Eq && n == 0UL {
          return c.op(0x45)
        }
      }
      push(b)
      c.op(
        match op {
          Add => 0x6a
          Sub => 0x6b
          Mul => 0x6c
          And => 0x71
          Or => 0x72
          Xor => 0x73
          Shl => 0x74
          Shr => 0x76
          Sar => 0x75
          Eq => 0x46
          Lt => 0x49
        },
      )
    }
    Select(cond, yes, no) => {
      push(yes)
      push(no)
      push(cond)
      c.op(0x1b)
    }
    Bit(a, pos) => {
      push(a)
      bit(pos)
    }
    Auxiliary(a, b, r) => {
      push(a)
      push(b)
      c.op(0x73)
      push(r)
      c.op(0x73)
      bit(4)
    }
    Overflow(a, b, r, sign, sub) => {
      push(a)
      push(b)
      c.op(0x73)
      if !sub {
        c.raw(b"\x41\x7f\x73")
      }
      push(a)
      push(r)
      c.raw(b"\x73\x71")
      bit(sign)
    }
    EvenParity(a) => {
      push(a)
      c.raw(b"\x41\xff\x01\x71\x69\x41\x01\x71\x45")
    }
    SignExtend(a, width) => {
      push(a)
      match width {
        8 => c.op(0xc0)
        16 => c.op(0xc1)
        _ => ()
      }
    }
    _ => abort("invalid dword plan")
  }
}
