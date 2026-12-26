// SPDX-License-Identifier: MIT

///|
/// A register that may be written is also loaded. An earlier instruction
/// can fault, and a write need not cover its entire bank or register.
/// Infer these masks once when preparing the block, never per visit.
fn prepared_state(
  steps : Array[Action],
  exit : Exit,
  graphs : Int32,
) -> (Int32, Int32, Bool) {
  let mut reads = 0
  let mut writes = @ir.PC_STATE | graphs
  let mut other = false
  fn read(slot : Int32) -> Unit {
    reads = reads | @ir.state_group(slot)
  }
  fn write(slot : Int32) -> Unit {
    writes = writes | @ir.state_group(slot)
  }
  fn address(base : Int32) -> Unit {
    if (base & 16) == 0 {
      read(base & 15)
    }
    if (base & 32) != 0 {
      read((base >> 6) & 15)
    }
  }
  fn flags() -> Unit {
    writes = writes | @ir.FLAG_STATE
  }
  fn binary(op : @x86.Alu, dst : Int32) -> Unit {
    if op is (Cmp | Test) {
      read(dst)
    } else {
      write(dst)
    }
    flags()
  }
  for action in steps {
    match action {
      Load(_, dst, base, _, _)
      | LoadLane(_, dst, base, _, _)
      | Address(dst, base, _, _)
      | ReadExtend(_, dst, base, _, _, _, _, _) => {
        address(base)
        write(dst)
      }
      Store(_, _, src, base, _, _, _) => {
        address(base)
        read(src)
      }
      StoreImmediate(_, _, _, base, _, _) => address(base)
      Copy(dst, src, _)
      | Field(dst, _, src, _, _, _, _, _)
      | Extend(dst, src, _, _, _)
      | Calculate(_, dst, src, _, _) => {
        read(src)
        write(dst)
      }
      Set(dst, _) => write(dst)
      Exchange(a, _, b, _, _) => {
        write(a)
        write(b)
      }
      AluReg(op, dst, src, _) => {
        read(src)
        binary(op, dst)
      }
      AluImm(op, dst, _, _) => binary(op, dst)
      CarryAlu(op, dst, src, _, _, _) => {
        if src >= 0 {
          read(src)
        }
        binary(op, dst)
      }
      AluLoad(_, op, dst, base, _, _) => {
        address(base)
        binary(op, dst)
      }
      ReadJump(_, base, _, _, dst, _, _, _, _, _) => {
        address(base)
        write(dst)
        flags()
      }
      TestReg(src, _, _) | TestJump(src, _, _, _, _, _) => {
        read(src)
        flags()
      }
      CompareMem(_, _, base, _, _, _) => {
        address(base)
        flags()
      }
      CompareReg(_, _, base, _, _, src) => {
        address(base)
        read(src)
        flags()
      }
      Clear(dst, _) | Unary(_, dst, _) => {
        write(dst)
        flags()
      }
      Shift(_, dst, _, src, _) => {
        read(src)
        write(dst)
        flags()
      }
      Multiply(dst, _, a, b, _) => {
        read(a)
        read(b)
        write(dst)
        flags()
      }
      MoveIf(_, dst, src, _) => {
        reads = reads | @ir.FLAG_STATE
        read(src)
        write(dst)
      }
      SetIf(_, dst, _) => {
        reads = reads | @ir.FLAG_STATE
        write(dst)
      }
      Push(_, _, src) => {
        read(src)
        write(@ir.SP)
      }
      Pop(_, dst) => {
        write(@ir.SP)
        write(dst)
      }
      Transfer(_, base, _, code, regs, adjust) => {
        read(base)
        if adjust != 0UL {
          write(@ir.SP)
        }
        // The descriptor replaces the first action of the group.
        // The remaining register actions still follow in the array.
        let first = regs.to_int() & 15
        if (code & 7) is (0 | 3) {
          write(first)
        } else {
          read(first)
        }
      }
      Wide(_, _, _, base, _, _, store) => {
        address(base)
        if store {
          reads = reads | @ir.VECTOR_STATE
        } else {
          writes = writes | @ir.VECTOR_STATE
        }
      }
      Packed(_, _, _, src, _, load) => {
        if load {
          address(src)
        }
        writes = writes | @ir.VECTOR_STATE
      }
      CopyWide(_, _)
      | ClearWide(_)
      | ShuffleDwords(_, _, _, _, _)
      | Scalar(_, _, _, _, _, _) => writes = writes | @ir.VECTOR_STATE
      Other(_, _, _) => {
        // The single-step path pulls other banks itself on demand.
        reads = reads | @ir.SCALAR_STATE
        other = true
      }
      Lifted(_) | Nop => ()
    }
  }
  match exit {
    Branch(_, _, _) => reads = reads | @ir.FLAG_STATE
    Call(_, _, _) | Ret(_, _, _) => write(@ir.SP)
    Indirect(_, _, base, _, _, call, _) => {
      address(base)
      if call {
        write(@ir.SP)
      }
    }
    Next(_) | Go(_) => ()
  }
  let required = reads | writes
  (required, if other { @ir.ALL_STATE } else { writes }, other || graphs != 0)
}
