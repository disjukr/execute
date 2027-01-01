// SPDX-License-Identifier: MIT

///|
/// The ABI parameters at 0..4 and fuel, stop, fault at 6..8 have the
/// same meanings as in a translated region. Keep the decoded stream
/// separate from mutable CPU state. It never points into guest memory.
const T_PC = 5

///|
const T_NEXT = 9

///|
const T_WORD = 10

///|
const T_LEFT = 11

///|
const T_RIGHT = 12

///|
const T_DATA = 13

///|
const T_ADDR = 14

///|
const T_TARGET = 15

///|
const T_CODE = 16

///|
const T_CURSOR = 17

///|
/// Word count while reading a plan, exclusive end pointer on dispatch.
const T_LIMIT = 34

///|
const T_OPERANDS = 35

///|
const T_PLAN = 0

///|
const T_EXECUTE = 1

///|
const T_DONE = 2

///|
const T_MOVE = 3

///|
const T_FLOAT = 13

///|
const T_UPPER = 14

///|
const T_STATUS = 15

///|
const T_TRANSFER = 16

///|
fn Code::t_read(c : Code, slot : Int32) -> Unit {
  c.get(FRAME)
  c.mem(0x29, 3, slot * 8)
}

///|
fn Code::t_word(c : Code, shift : Int32, mask : UInt64) -> Unit {
  c.get(T_WORD)
  if shift > 0 {
    c.lit(shift.to_uint64())
    c.op(0x88)
  }
  c.lit(mask)
  c.op(0x83)
}

///|
fn Code::t_operand(c : Code, offset : Int32) -> Unit {
  // Memory 0 is the guest, memory 1 the CPU's private words.
  c.get(T_CURSOR)
  c.raw(b"\x29\x43\x01")
  c.uint(8 * offset)
}

///|
fn Code::t_slot(c : Code, shift : Int32) -> Unit {
  c.get(FRAME)
  c.t_word(shift - 3, 2040UL)
  c.op(0x7c)
}

///|
fn Code::t_get(c : Code, shift : Int32) -> Unit {
  c.t_slot(shift)
  c.mem(0x29, 3, 0)
}

///|
fn Code::t_address(c : Code, lea~ : Bool = false) -> Unit {
  // Flat and segmented bases use the same frame offset. Only
  // the two absent-base codes need to skip the register load.
  c.t_operand(1)
  c.set(T_ADDR)
  c.t_word(32, 31UL)
  c.lit(@tape.NO_BASE32.to_uint64())
  c.raw(b"\x54\x04\x40")
  c.get(T_ADDR)
  c.t_get_mode(32)
  c.op(0x7c)
  c.set(T_ADDR)
  c.op(0x0b)
  c.t_word(32, 32UL)
  c.raw(b"\xa7\x04\x40")
  c.get(T_ADDR)
  c.t_get_mode(38)
  c.t_word(42, 3UL)
  c.raw(b"\x86\x7c")
  c.set(T_ADDR)
  c.op(0x0b)
  if !lea {
    // Unsigned range test for BASE32 .. NO_BASE32 inclusive.
    c.t_word(32, 31UL)
    c.lit(@tape.BASE32.to_uint64())
    c.op(0x7d)
    c.lit((@tape.NO_BASE32 - @tape.BASE32).to_uint64())
    c.raw(b"\x58\x04\x40")
    // Trim the entire effective offset before adding the current
    // full-width segment base, including on a shared tape hit.
    c.get(T_ADDR)
    c.raw(b"\xa7\xad")
    c.get(FRAME)
    c.t_operand(1)
    c.raw(b"\x42\x20\x88\x7c")
    c.mem(0x29, 3, 0)
    c.op(0x7c)
    c.set(T_ADDR)
    c.op(0x0b)
  }
}

///|
fn Code::t_get_mode(c : Code, shift : Int32) -> Unit {
  c.get(FRAME)
  c.t_word(shift - 3, 120UL)
  c.op(0x7c)
  c.mem(0x29, 3, 0)
}

///|
fn Code::t_condition(c : Code, shift~ : Int32 = 8) -> Unit {
  // x86 conditions come in positive/negative pairs.
  c.t_word(shift, 15UL)
  c.set(T_LEFT)
  for i in 0..<8 {
    if i < 7 {
      c.get(T_LEFT)
      c.lit((2 * i + 1).to_uint64())
      c.raw(b"\x58\x04\x7e")
    }
    match i {
      0 => c.t_read(@ir.OF)
      1 => c.t_read(@ir.CF)
      2 => c.t_read(@ir.ZF)
      3 => {
        c.t_read(@ir.CF)
        c.t_read(@ir.ZF)
        c.op(0x84)
      }
      4 => c.t_read(@ir.SF)
      5 => c.t_read(@ir.PF)
      _ => {
        c.t_read(@ir.SF)
        c.t_read(@ir.OF)
        c.op(0x85)
        if i == 7 {
          c.t_read(@ir.ZF)
          c.op(0x84)
        }
      }
    }
    if i < 7 {
      c.op(0x05)
    }
  }
  for _ in 0..<7 {
    c.op(0x0b)
  }
  c.get(T_LEFT)
  c.raw(b"\x42\x01\x83\x85\xa7")
}

///|
const T_LEASE_TAGS = 0

///|
const T_LOW_PAGES = 1

///|
const T_SHARING = 3

///|
/// Leave a physical stripe on the stack for a checked read or
/// update. The caller proved the whole operand fits one low page.
/// Never speculate through page services or executable aliases.
fn Code::t_resident_stripe(
  c : Code,
  address : Int32,
  host : Int32,
  update : Bool,
  slow : Int32,
) -> Unit {
  c.with_index(0x23, T_SHARING)
  c.raw(b"\x41\x02\x47")
  c.with_index(0x0d, slow)
  c.with_index(0x23, T_TRACE)
  c.raw(b"\x41\x01\x71")
  c.with_index(0x0d, slow)
  c.get(FRAME)
  c.get(address)
  c.lit(0xfffff000UL)
  c.op(0x83)
  c.lit(if update { 3UL } else { 1UL })
  c.op(0x84)
  c.with_index(0x10, T_PROBE)
  c.tee(host)
  c.lit(4095UL)
  c.raw(b"\x83\xa7")
  c.with_index(0x0d, slow)
  c.stripe(FRAME, host)
}

///|
/// Only a live mapping lease can replace a single memory operation.
/// A miss falls through to the adapter with the original operands.
fn Code::t_direct_move(c : Code, write : Bool, wide : Bool) -> Unit {
  c.raw(b"\x02\x40")
  c.with_index(0x23, T_LEASE_TAGS)
  c.raw(b"\x45\x0d\x00")
  c.with_index(0x23, T_LOW_PAGES)
  c.raw(b"\x50\x0d\x00")
  c.get(T_ADDR)
  c.lit(0xffffffff00000fffUL)
  c.op(0x83)
  c.lit(if wide { 4088UL } else { 4092UL })
  c.raw(b"\x56\x0d\x00")
  // Both exits overwrite STOP with the result of this operation.
  c.low_frame(T_LOW_PAGES, STOP, 0, address=T_ADDR)
  c.get(T_ADDR)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
  if write {
    c.get(T_DATA)
    c.mem(if wide { 0x37 } else { 0x3e }, 0, 0)
    c.lit(0UL)
  } else {
    c.mem(if wide { 0x29 } else { 0x35 }, 0, 0)
  }
  c.set(T_DATA)
  c.lit(0UL)
  c.set(STOP)
  c.raw(b"\x0c\x01\x0b")
}

///|
/// The single-access helpers validate the entire operand before any
/// write. On a split the general step restarts at the same guest PC.
fn Code::t_access(
  c : Code,
  write : Bool,
  slow : Int32,
  fixed~ : Int32 = 0,
  direct64~ : Bool = false,
  control~ : Bool = false,
) -> Unit {
  fn call(index : Int32) -> Unit {
    let direct = index == 2 || (index == 3 && direct64)
    if direct {
      c.raw(b"\x02\x40")
      c.t_direct_move(write, index == 3)
    }
    c.get(FRAME)
    c.get(T_ADDR)
    if write {
      c.get(T_DATA)
    } else {
      c.lit(0UL)
    }
    c.with_index(0x10, T_MOVE + (if write { 4 } else { 0 }) + index)
    c.set(STOP)
    c.set(T_DATA)
    if direct {
      c.op(0x0b)
    }
  }
  if fixed != 0 {
    call(if fixed == 4 { 2 } else { 3 })
  } else if control {
    // The batch planner excludes control instructions. Only a word
    // or dword can occur here, with no leased loop to release.
    c.t_word(24, 4UL)
    c.raw(b"\xa7\x04\x40")
    call(2)
    c.op(0x05)
    call(1)
    c.op(0x0b)
  } else {
    c.raw(b"\x02\x40")
    c.t_leased_access(write)
    for i in [3, 2, 0] {
      c.t_word(24, 255UL)
      c.lit(1UL << i)
      c.raw(b"\x51\x04\x40")
      call(i)
      c.op(0x05)
    }
    call(1)
    c.raw(b"\x0b\x0b\x0b")
  }
  let slow = if fixed != 0 || control { slow } else { slow + 1 }
  c.get(STOP)
  c.raw(b"\x50\x45\x04\x40")
  c.get(STOP)
  c.lit(26UL)
  c.op(0x51)
  c.with_index(0x0d, slow + 1)
  c.get(T_DATA)
  c.set(FAULT)
  c.with_index(0x0c, slow + 5)
  c.op(0x0b)
  if write {
    c.get(T_DATA)
    c.raw(b"\x42\x09\x7e")
    c.set(STOP)
  }
  if fixed == 0 && !control {
    c.op(0x0b)
  }
}

///|
/// Test the same 48-bit canonical range as the lifted near transfer.
fn Code::t_invalid_target64(c : Code, slot : Int32) -> Unit {
  c.get(slot)
  c.lit(0x800000000000UL)
  c.raw(b"\x7c\x42\x30\x88\x50\x45")
}

///|
fn Code::t_target32(c : Code, slot : Int32, slow : Int32) -> Unit {
  // The high dword holds the distance from the compatibility CS limit
  // to 2^32-1. On a fault the generated handler reports the exact PC.
  c.get(slot)
  c.t_read(@ir.CODE_SELECTORS)
  c.raw(b"\x42\x20\x88\x7c\x42\x20\x88\x50\x45")
  c.with_index(0x0d, slow)
}

///|
/// Keep the logical ESP distinct from the translated SS address. Calls
/// validate before the push. RET validates after the pop read and before
/// either register changes, even for an unsigned 65535-byte cleanup.
fn Code::t_stack32(c : Code, op : Int32, slow : Int32) -> Unit {
  let pop = op is (@tape.RETURN32 | @tape.POP32)
  let call = op is (@tape.CALL32 | @tape.PUSH_IP32 | @tape.CALL_MEM32)
  // A memory source can itself use ESP or alias the destination.
  // Read it before any target validation or stack adjustment.
  if op is (@tape.PUSH_MEM32 | @tape.CALL_MEM32) {
    c.t_address()
    c.t_access(false, slow, fixed=4)
  }
  if call {
    if op == @tape.CALL32 {
      c.t_operand(1)
    } else if op == @tape.CALL_MEM32 {
      c.get(T_DATA)
    } else {
      c.t_get(8)
      c.raw(b"\xa7\xad")
    }
    c.set(T_TARGET)
    c.t_target32(T_TARGET, slow)
    c.get(T_NEXT)
    c.set(T_DATA)
  } else if op == @tape.PUSH_IMM32 {
    c.t_operand(1)
    c.set(T_DATA)
  } else if op == @tape.PUSH32 {
    c.t_get(8)
    c.set(T_DATA)
  }
  c.t_read(@ir.SP)
  if !pop {
    c.raw(b"\x42\x04\x7d")
  }
  c.raw(b"\xa7\xad")
  c.tee(T_LEFT)
  c.t_read(@ir.DATA_BASES + 2)
  c.op(0x7c)
  c.set(T_ADDR)
  c.t_access(!pop, slow, fixed=4)
  if op == @tape.RETURN32 {
    c.t_target32(T_DATA, slow)
    c.get(T_DATA)
    c.set(T_NEXT)
  }
  c.get(FRAME)
  c.get(T_LEFT)
  if pop {
    c.t_operand(1)
    c.raw(b"\x7c\xa7\xad")
  }
  c.mem(0x37, 3, @ir.SP * 8)
  if op == @tape.POP32 {
    c.t_slot(8)
    c.get(T_DATA)
    c.mem(0x37, 3, 0)
  } else if call {
    c.get(T_TARGET)
    c.set(T_NEXT)
  }
}

///|
fn Code::t_push(c : Code, slow : Int32) -> Unit {
  c.t_read(@ir.SP)
  c.raw(b"\x42\x08\x7d")
  c.set(T_ADDR)
  c.t_access(true, slow, fixed=8)
  c.save(@ir.SP, T_ADDR)
}

///|
/// Grouped GPR, stack and return transfers leave the frame untouched
/// on a miss. A single checked step then handles the original first PC.
fn Code::t_transfer(c : Code, slow : Int32, narrow~ : Bool = false) -> Unit {
  fn bytes() -> Unit {
    c.t_word(24, 248UL)
    if narrow {
      c.raw(b"\x42\x01\x88")
    }
  }
  c.t_word(16, 255UL)
  c.tee(T_LEFT)
  c.get(FUEL)
  c.op(0x5a)
  c.with_index(0x0d, slow)
  c.get(FRAME)
  c.t_get(8)
  c.t_operand(1)
  c.op(0x7c)
  if narrow {
    // A nonaligned segment can hide a 32-bit offset wrap within
    // one host page. Let individual instructions handle that case.
    c.raw(b"\xa7\xad")
    c.tee(T_ADDR)
    bytes()
    c.op(0x7c)
    c.lit(0x100000000UL)
    c.op(0x56)
    c.with_index(0x0d, slow)
    c.get(T_ADDR)
    c.get(FRAME)
    c.t_operand(1)
    c.raw(b"\x42\x20\x88\x7c")
    c.mem(0x29, 3, 0)
    c.op(0x7c)
  }
  c.t_word(24, 255UL)
  c.op(0xa7)
  c.t_operand(2)
  c.with_index(0x10, T_TRANSFER)
  c.op(0x50)
  c.with_index(0x0d, slow)
  // Skip only the *additional* instructions. The main loop accounts
  // for the first word exactly as for a normal move.
  c.get(FUEL)
  c.get(T_LEFT)
  c.op(0x7d)
  c.set(FUEL)
  c.get(T_CURSOR)
  c.get(T_LEFT)
  c.raw(b"\xa7\x41\x18\x6c\x6a")
  c.set(T_CURSOR)
  c.t_word(32, 3UL)
  c.raw(b"\xa7\x04\x40")
  c.get(FRAME)
  c.t_read(@ir.SP)
  c.t_word(32, 2UL)
  c.raw(b"\xa7\x04\x7e\x42\x00")
  bytes()
  c.raw(b"\x7d\x05")
  bytes()
  c.raw(b"\x0b\x7c")
  if narrow {
    c.raw(b"\xa7\xad")
  }
  c.mem(0x37, 3, @ir.SP * 8)
  c.op(0x0b)
  if !narrow {
    c.t_word(24, 7UL)
    c.raw(b"\x42\x03\x51\x04\x7e")
    c.get(FRAME)
    c.t_read(@ir.SP)
    c.t_operand(1)
    c.op(0x7c)
    c.mem(0x37, 3, @ir.SP * 8)
    c.t_read(@ir.PC)
    c.op(0x05)
  }
  c.get(T_PC)
  c.t_word(44, 255UL)
  c.op(0x7c)
  if !narrow {
    c.op(0x0b)
  }
  c.set(T_NEXT)
}

///|
fn Code::t_action(c : Code, op : Int32, slow : Int32) -> Unit {
  match op {
    @tape.HANDLER => {
      c.t_operand(1)
      c.op(0xa7)
      c.set(T_OPERANDS)
      c.with_index(0x0c, slow)
    }
    @tape.X87_REG =>
      if @ir.x87_observation() {
        c.with_index(0x0c, slow)
      } else {
        c.t_x87_register(slow)
      }
    @tape.X87_ARITH =>
      if @ir.x87_observation() {
        c.with_index(0x0c, slow)
      } else {
        c.t_word(8, @tape.FP_MEMORY.to_uint64())
        c.raw(b"\xa7\x04\x40")
        c.t_address()
        c.op(0x0b)
        c.get(FRAME)
        c.get(T_PC)
        c.get(T_WORD)
        c.get(T_ADDR)
        c.with_index(0x10, T_X87_ARITH)
        c.op(0x45)
        c.with_index(0x0d, slow)
      }
    @tape.CONTROL_LOAD | @tape.CONTROL_STORE | @tape.FWAIT =>
      if @ir.x87_observation() {
        c.with_index(0x0c, slow)
      } else {
        c.t_control(op, slow)
      }
    @tape.FIST
    | @tape.FLD32
    | @tape.FST32
    | @tape.FLD64
    | @tape.FST64
    | @tape.FILD32 =>
      if @ir.x87_observation() {
        c.with_index(0x0c, slow)
      } else {
        c.t_x87_memory(op, slow)
      }
    @tape.TRANSFER => c.t_transfer(slow)
    @tape.TRANSFER32 => c.t_transfer(slow, narrow=true)
    @tape.ALU => c.t_alu(slow)
    @tape.UPDATE32 => c.t_update32(slow)
    @tape.TEST_REG => c.t_test_reg()
    @tape.SHIFT => c.t_shift()
    @tape.FIELD => c.t_field(slow)
    @tape.COMPARE_FLOAT => c.t_compare(slow)
    @tape.PRODUCT => c.t_product(slow)
    @tape.CMOV | @tape.SETCC => c.t_select(op, slow)
    @tape.WIDE_COPY
    | @tape.WIDE_LOAD
    | @tape.WIDE_STORE
    | @tape.LANE_COPY
    | @tape.LANE_LOAD
    | @tape.SHUFFLE
    | @tape.VECTOR_LOGIC => c.t_vector(op, slow)
    @tape.FLOAT | @tape.FLOAT4 => c.t_float(op == @tape.FLOAT4, slow)
    @tape.NOP => ()
    @tape.COPY => {
      c.t_slot(8)
      c.t_get(16)
      c.t_operand(1)
      c.op(0x83)
      c.mem(0x37, 3, 0)
    }
    @tape.SET => {
      c.t_slot(8)
      c.t_operand(1)
      c.mem(0x37, 3, 0)
    }
    @tape.GO => {
      c.t_operand(1)
      c.set(T_NEXT)
    }
    @tape.BRANCH => {
      c.t_condition()
      c.raw(b"\x04\x40")
      c.t_operand(1)
      c.set(T_NEXT)
      c.op(0x0b)
    }
    @tape.ADDR => {
      c.t_address(lea=true)
      c.t_slot(8)
      c.get(T_ADDR)
      c.t_operand(2)
      c.op(0x83)
      c.mem(0x37, 3, 0)
    }
    @tape.LOAD => {
      c.t_address()
      c.t_access(false, slow)
      c.t_slot(8)
      c.get(T_DATA)
      c.mem(0x37, 3, 0)
    }
    @tape.STORE | @tape.STORE_IMM => {
      c.t_address()
      if op == @tape.STORE {
        c.t_get(8)
        c.t_word(44, 63UL)
        c.op(0x88)
      } else {
        c.t_operand(2)
      }
      c.set(T_DATA)
      c.t_access(true, slow)
    }
    @tape.INDIRECT32 => {
      c.t_get(8)
      c.raw(b"\xa7\xad")
      c.set(T_NEXT)
    }
    @tape.INDIRECT_MEM32 => {
      c.t_address()
      c.t_access(false, slow, fixed=4)
      c.get(T_DATA)
      c.set(T_NEXT)
    }
    @tape.CALL32
    | @tape.CALL_MEM32
    | @tape.PUSH_IMM32
    | @tape.PUSH_MEM32
    | @tape.PUSH_IP32
    | @tape.RETURN32
    | @tape.PUSH32
    | @tape.POP32 => c.t_stack32(op, slow)
    @tape.PUSH => {
      c.t_get(8)
      c.set(T_DATA)
      c.t_push(slow)
    }
    @tape.POP | @tape.RETURN => {
      c.t_read(@ir.SP)
      c.set(T_ADDR)
      c.t_access(false, slow, fixed=8)
      if op == @tape.RETURN {
        c.t_invalid_target64(T_DATA)
        c.with_index(0x0d, slow)
      }
      c.get(FRAME)
      c.get(T_ADDR)
      c.t_operand(1)
      c.op(0x7c)
      c.mem(0x37, 3, @ir.SP * 8)
      if op == @tape.POP {
        c.t_slot(8)
        c.get(T_DATA)
        c.mem(0x37, 3, 0)
      } else {
        c.get(T_DATA)
        c.set(T_NEXT)
      }
    }
    @tape.CALL
    | @tape.INDIRECT
    | @tape.PUSH_IP
    | @tape.INDIRECT_MEM
    | @tape.CALL_MEM => {
      if op == @tape.CALL {
        c.t_operand(1)
      } else if op == @tape.INDIRECT_MEM || op == @tape.CALL_MEM {
        c.t_address()
        c.t_access(false, slow, fixed=8)
        c.get(T_DATA)
      } else {
        c.t_get(8)
      }
      c.set(T_TARGET)
      c.t_invalid_target64(T_TARGET)
      c.with_index(0x0d, slow)
      if op == @tape.CALL || op == @tape.PUSH_IP || op == @tape.CALL_MEM {
        c.get(T_NEXT)
        c.set(T_DATA)
        c.t_push(slow)
      }
      c.get(T_TARGET)
      c.set(T_NEXT)
    }
    @tape.SYSTEM => {
      c.t_operand(1)
      c.tee(STOP)
      c.raw(b"\x42\x0c\x51\x04\x40")
      // SYSCALL exposes the return address and the incoming flags.
      c.save(1, T_NEXT)
      c.get(FRAME)
      c.t_read(@ir.REST)
      for i, bit in [0, 2, 4, 6, 7, 11] {
        c.t_read(@ir.CF + i)
        if bit != 0 {
          c.lit(bit.to_uint64())
          c.op(0x86)
        }
        c.op(0x84)
      }
      c.mem(0x37, 3, 11 * 8)
      c.op(0x0b)
    }
    @tape.DECODE | @tape.TRAP => {
      if op == @tape.TRAP {
        c.get(T_PC)
        c.set(FAULT)
      }
      c.t_operand(1)
      c.set(STOP)
      c.with_index(0x0c, slow + 4)
    }
    _ => abort("bad Tier 0 opcode")
  }
}

///|
fn tier0_loop() -> Code {
  let c = Code::new(short_access=true, versioned=true)
  // 5..15 i64, 16 stream, 17 byte cursor, 18..23 integer scratch,
  // 24..26 vector operands, 27..33 leased loop state, 34 end pointer,
  // 35 decoded arguments (zero for a checked single-instruction retry),
  // 36 carry forwarded inside a register-only stretch.
  c.raw(b"\x07\x0b\x7e\x02\x7f\x06\x7e\x03\x7b\x07\x7e\x02\x7f\x01\x7e")
  c.t_read(@ir.PC)
  c.set(T_PC)
  c.get(BUDGET)
  c.set(FUEL)
  c.raw(b"\x02\x40\x03\x40")
  c.get(FUEL)
  c.raw(b"\x50\x0d\x01")
  c.get(T_PC)
  c.get(BASE)
  c.op(0x7d)
  c.lit(4096UL)
  c.raw(b"\x5a\x04\x40\x42\x01")
  c.set(STOP)
  c.raw(b"\x0c\x02\x0b")
  c.get(FRAME)
  c.get(T_PC)
  c.get(FUEL)
  c.get(SIZE)
  c.op(0xa7)
  c.with_index(0x10, T_PLAN)
  c.tee(T_RIGHT)
  c.op(0xa7)
  c.set(T_CODE)
  c.get(T_RIGHT)
  c.raw(b"\x42\x20\x88\xa7")
  c.tee(T_LIMIT)
  // With zero words the low half is a stop code, never a pointer.
  c.raw(b"\x45\x04\x40")
  c.get(T_CODE)
  c.op(0xad)
  c.set(STOP)
  // A linked entry can become hot before its first instruction. Let
  // the caller handle promotion without turning a zero-length native
  // prefix into an Outside exit or disturbing a previous committed PC.
  c.get(SIZE)
  c.raw(b"\x42\x20\x88\xa7")
  c.get(BUDGET)
  c.get(FUEL)
  c.raw(b"\x51\x71\x04\x40")
  c.get(T_PC)
  c.get(FUEL)
  c.get(STOP)
  c.with_index(0x10, T_DONE)
  c.raw(b"\x42\x00\x0f\x0b")
  c.raw(b"\x0c\x02\x0b")
  c.get(T_CODE)
  c.set(T_CURSOR)
  c.t_begin_loop()
  // T_LIMIT holds the word count up to this point. Move the scale
  // and base addition out of the inner loop for every operand.
  c.get(T_LIMIT)
  c.raw(b"\x41\x03\x74")
  c.get(T_CODE)
  c.op(0x6a)
  c.set(T_LIMIT)
  c.raw(b"\x03\x40")
  c.t_operand(0)
  c.tee(T_WORD)
  c.raw(b"\x42\x3c\x88")
  c.get(T_PC)
  c.op(0x7c)
  c.set(T_NEXT)
  // Common commit, then the slow single-step exit, then opcode labels.
  c.raw(b"\x02\x40\x02\x40")
  for _ in 0..<@tape.COUNT {
    c.raw(b"\x02\x40")
  }
  c.t_word(0, 255UL)
  c.op(0xa7)
  c.with_index(0x0e, @tape.COUNT)
  for i in 0..<@tape.COUNT {
    c.uint(i)
  }
  c.uint(@tape.COUNT)
  for i in 0..<@tape.COUNT {
    c.op(0x0b)
    let slow = @tape.COUNT - 1 - i
    c.t_action(i, slow)
    c.with_index(0x0c, slow + 1)
  }
  c.op(0x0b)
  c.save(@ir.PC, T_PC)
  c.get(FRAME)
  c.get(T_PC)
  c.get(T_OPERANDS)
  c.with_index(0x10, T_EXECUTE)
  c.raw(b"\x41\x00")
  c.set(T_OPERANDS)
  c.tee(T_RIGHT)
  c.raw(b"\x42\x01\x88")
  c.tee(STOP)
  c.raw(b"\x50\x45\x04\x40")
  c.t_read(@ir.SLOTS + 1)
  c.set(FAULT)
  c.op(0x0b)
  c.get(T_RIGHT)
  c.raw(b"\x42\x01\x83\x50\x0d\x03")
  c.t_read(@ir.PC)
  c.set(T_NEXT)
  c.op(0x0b)
  c.get(T_NEXT)
  c.set(T_PC)
  c.get(FUEL)
  c.raw(b"\x42\x01\x7d")
  c.tee(FUEL)
  c.raw(b"\x50\x04\x40")
  c.get(T_TRIPS)
  c.raw(b"\x50\x45\x04\x40")
  c.t_release()
  c.raw(b"\x0b\x0c\x03\x0b")
  c.get(STOP)
  c.raw(b"\x50\x45\x0d\x02")
  c.get(T_CURSOR)
  c.raw(b"\x41\x18\x6a")
  c.tee(T_CURSOR)
  c.get(T_LIMIT)
  c.raw(b"\x49\x0d\x00")
  c.t_continue()
  c.op(0x0b)
  c.get(SIZE)
  c.raw(b"\xa7\x41\x7e\x46\x04\x40\x42\x01")
  c.set(STOP)
  c.raw(b"\x0c\x02\x0b\x0c\x00\x0b\x0b")
  c.save(@ir.PC, T_PC)
  c.save(@ir.SLOTS, STOP)
  c.save(@ir.SLOTS + 1, FAULT)
  c.get(T_PC)
  c.get(FUEL)
  c.get(STOP)
  c.with_index(0x10, T_DONE)
  c.get(BUDGET)
  c.get(FUEL)
  c.raw(b"\x7d\x0b")
  c
}
