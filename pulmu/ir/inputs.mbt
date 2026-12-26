// SPDX-License-Identifier: MIT

///|
/// Visit value references in evaluation order. Widths, offsets, masks,
/// parameter numbers and other immediates are never register indices.
/// Unlike a rewriting pass this walk constructs no replacement nodes.
pub fn Node::each_input(self : Node, visit : (Int32) -> Unit) -> Unit {
  match self {
    Literal(_) | Parameter(_) | CodeAddress(_) => ()
    CommitIf(cond, writes) => {
      visit(cond)
      for (_, value) in writes {
        visit(value)
      }
    }
    FloatMeta(a)
    | Int32ToDouble(a, _)
    | SignExtend(a, _)
    | Float4Half(a, _)
    | Bit(a, _)
    | EvenParity(a)
    | Count(_, a)
    | ByteSwap(a, _)
    | SkipIfZero(a, _)
    | TrapIf(a, _)
    | Check(a, _, _, _)
    | Load(a, _, _) => visit(a)
    Bin(_, a, b)
    | FloatBinary(_, _, a, b)
    | Narrow(_, _, a, b)
    | MoveMask(_, a, b)
    | PackedShift(_, _, a, b)
    | Lanes(_, _, a, b) => {
      visit(a)
      visit(b)
    }
    Quotient(a, b, c)
    | Select(a, b, c)
    | Auxiliary(a, b, c)
    | Overflow(a, b, c, _, _)
    | Swizzle(a, b, c)
    | Carry(a, b, _, c)
    | Borrow(a, b, c) => {
      visit(a)
      visit(b)
      visit(c)
    }
    Shuffle(a, b, c, d, _) => {
      visit(a)
      visit(b)
      visit(c)
      visit(d)
    }
    FloatEval(_, a, b, c, d, ctrl) | Float4(_, a, b, c, d, ctrl) => {
      visit(a)
      visit(b)
      visit(c)
      visit(d)
      visit(ctrl)
    }
    Assist(_, a, b, c, d, n, m) => {
      visit(a)
      visit(b)
      visit(c)
      visit(d)
      visit(n)
      visit(m)
    }
  }
}

///|
/// Include direct register copies and store sources as well as the
/// inputs of the expression graph. Writes are simultaneous.
pub fn Step::each_input(self : Step, visit : (Int32) -> Unit) -> Unit {
  for n in self.nodes {
    n.each_input(visit)
  }
  for store in self.stores {
    visit(store.address)
    visit(store.value)
  }
  for (_, value) in self.writes {
    visit(value)
  }
}

///|
/// A bank that is only written still has to be loaded before a partial
/// update. Saving the whole bank must preserve the untouched registers.
pub fn Step::state_banks(self : Step) -> Int32 {
  let mut required = SCALAR_STATE
  fn touch(id : Int32) -> Unit {
    if id >= XMM && id < SLOTS {
      required = required | (if id < FCW { VECTOR_STATE } else { SYSTEM_STATE })
    }
  }
  self.each_input(touch)
  for (id, _) in self.writes {
    touch(id)
  }
  required
}
