// SPDX-License-Identifier: MIT

///|
const FRAME = 0

///|
const BASE = 1

///|
const DATA = 2

///|
const SIZE = 3

///|
const BUDGET = 4

///|
const VECTOR = 5

///|
/// Decrement only after committing an instruction or a guarded
/// fragment. The caller receives BUDGET - FUEL on every exit.
const FUEL = 6

///|
const STOP = 7

///|
const FAULT = 8

///|
const DISPATCH = 17

///|
const ORIGIN = 18

///|
const STAMP = 21

///|
const FP_PACKED = 22

///|
const FP_STATUS = 23

///|
const EPOCH = 24

///|
const READ_WORD = 25

///|
const WRITE_WORD = 26

///|
const OWNER = 27

///|
/// Remaining budget on acquisition of the first shared stripe.
const ACQUIRED_FUEL = 28

///|
const BANK = 29

///|
const STREAM_BANK : Int32 = BANK + 3 * 6

///|
const SPLIT_BANK : Int32 = STREAM_BANK + 16 * 6

///|
const SAVED_PTR : Int32 = SPLIT_BANK + 6

///|
const LOOP_LIMIT : Int32 = SAVED_PTR + 1

///|
const SECOND_OWNER : Int32 = LOOP_LIMIT + 1

///|
const SECOND_WORD : Int32 = SECOND_OWNER + 1

///|
const SECOND_STAMP : Int32 = SECOND_WORD + 1

///|
const VECTOR_SOURCE : Int32 = SECOND_STAMP + 1

///|
const VECTOR_TEMPS = 8

///|
const PARAM : Int32 = VECTOR_SOURCE + VECTOR_TEMPS

///|
const WALK_RETRY : Int32 = PARAM + 2

///|
const ROUTE_FUEL : Int32 = WALK_RETRY + 1

///|
const MOVE_TAG : Int32 = ROUTE_FUEL + 1

///|
const MOVE_DELTA : Int32 = MOVE_TAG + 1

///|
const MOVE_ADDRESS : Int32 = MOVE_DELTA + 1

///|
const FIELD_PTR : Int32 = MOVE_ADDRESS + 1

///|
const STACK_PTR : Int32 = FIELD_PTR + 1

///|
const FP_PENDING : Int32 = STACK_PTR + 1

///|
const FLAG_TAG : Int32 = FP_PENDING + 1

///|
const FLAG_COPY : Int32 = FLAG_TAG + 1

///|
const STACK_COPY : Int32 = FLAG_COPY + 4

///|
const ADDRESS_COPY : Int32 = STACK_COPY + @optimize.STACK_COPIES

///|
const RANGE_COPY : Int32 = ADDRESS_COPY + @optimize.REGION_COPIES

///|
const READ_COPY : Int32 = RANGE_COPY + @optimize.REGION_COPIES

///|
const RANGE_ROOM : Int32 = READ_COPY + @optimize.REGION_COPIES

///|
const RANGE_ADDRESS : Int32 = RANGE_ROOM + 1

///|
const RANGE_FAILED : Int32 = RANGE_ADDRESS + 1

///|
const WORD_HOST : Int32 = RANGE_FAILED + 1

///|
const WORD_BITS : Int32 = WORD_HOST + 1

///|
const WORD_IN : Int32 = WORD_BITS + 1

///|
const WORD_VALUE : Int32 = WORD_IN + 1

///|
const WORD_PTR : Int32 = WORD_VALUE + 1

///|
const MAP_IN : Int32 = WORD_PTR + 1

///|
const MAP_GUEST : Int32 = MAP_IN + 1

///|
const MAP_OFFSET : Int32 = MAP_GUEST + 1

///|
const MAP_OUT : Int32 = MAP_OFFSET + 1

///|
const VALUE : Int32 = MAP_OUT + 1

///|
fn Code::value(self : Code, id : Int32) -> Unit {
  // Only scalar consumers, including exception paths, need a lane.
  if id >= @ir.SLOTS && self.vector_count > 0 {
    for i = self.vector_count - 1; i >= 0; i = i - 1 {
      let lo = self.vector_ids[i]
      if id == lo || id == lo + 1 {
        self.get(VECTOR_SOURCE + i)
        self.raw(b"\xfd\x1d")
        self.op(id - lo)
        return
      }
    }
  }
  if id >= @ir.SLOTS && self.typed is Some(temps) {
    if temps.graph is Some(_) && self.read_real(0, id) {
      return
    }
    if temps.active is Some(s) && self.read_word(temps, s, id - @ir.SLOTS) {
      return
    }
  }
  if id >= @ir.SLOTS && self.constants is Some(nodes) {
    match nodes[id - @ir.SLOTS] {
      Literal(n) => return self.lit(n)
      CodeAddress(n) => return self.address(n)
      node if self.stack is Some(uses) && uses[id - @ir.SLOTS] == 1 =>
        return self.node(node, 0, id)
      _ => ()
    }
  }
  if id >= @ir.SLOTS &&
    self.aliases is Some(table) &&
    table[id - @ir.SLOTS] != 0 {
    self.get(self.slot(table[id - @ir.SLOTS]))
  } else {
    self.get(self.slot(id))
  }
}

///|
fn Code::binary(self : Code, op : @ir.Binary) -> Unit {
  self.op(
    match op {
      Add => 0x7c
      Mul => 0x7e
      Sub => 0x7d
      And => 0x83
      Or => 0x84
      Xor => 0x85
      Shl => 0x86
      Shr => 0x88
      Sar => 0x87
      Eq => 0x51
      Lt => 0x54
    },
  )
  if op is (Eq | Lt) {
    self.op(0xad)
  }
}

///|
fn Code::on_fault(
  self : Code,
  depth : Int32,
  status : Int32,
  a : Int32,
) -> Unit {
  self.raw(b"\x04\x40")
  if self.held {
    self.release()
  }
  self.lit(status.to_uint64())
  self.set(STOP)
  self.value(a)
  self.set(FAULT)
  self.with_index(0x0c, depth + 1)
  self.op(0x0b)
}

///|
fn Code::require_aligned(
  self : Code,
  depth : Int32,
  a : Int32,
  bytes : Int32,
) -> Unit {
  self.value(a)
  self.lit((bytes - 1).to_uint64())
  self.raw(b"\x83\x50\x45")
  self.on_fault(depth, 6, a)
}

///|
/// Use subtraction for both range tests, so the last byte never
/// wraps through zero. The region owner validates the host mapping.
fn Code::check(
  self : Code,
  depth : Int32,
  a : Int32,
  bytes : Int32,
  aligned : Bool,
  write : Bool,
  id : Int32,
) -> Unit {
  if aligned {
    self.require_aligned(depth, a, bytes)
  }
  if self.paged {
    self.map_operand(depth, a, bytes, write, id, aligned~)
    return
  }
  self.get(SIZE)
  self.lit(bytes.to_uint64())
  self.op(0x54)
  self.value(a)
  self.get(BASE)
  self.op(0x7d)
  self.get(SIZE)
  self.lit(bytes.to_uint64())
  self.op(0x7d)
  self.raw(b"\x56\x72")
  self.on_fault(depth, if write { 8 } else { 7 }, a)
  self.get(DATA)
  self.value(a)
  self.get(BASE)
  self.raw(b"\x7d\x7c")
}

///|
fn Code::carry(
  self : Code,
  a : Int32,
  b : Int32,
  cin : Int32,
  mask : UInt64?,
) -> Unit {
  // carry = a > mask-b || (a == mask-b && cin)
  // borrow = a < b || (a == b && cin)
  let plain = cin >= @ir.SLOTS &&
    self.constants is Some(nodes) &&
    nodes[cin - @ir.SLOTS] is Literal(0UL)
  for i in 0..<2 {
    self.value(a)
    if mask is Some(m) {
      self.lit(m)
      self.value(b)
      self.op(0x7d)
    } else {
      self.value(b)
    }
    self.op(if i == 1 { 0x51 } else if mask is Some(_) { 0x56 } else { 0x54 })
    if plain {
      self.op(0xad)
      return
    }
  }
  self.value(cin)
  self.raw(b"\x50\x45\x71\x72\xad")
}

///|
fn Code::float_eval(
  self : Code,
  code : Int32,
  a : Int32,
  ah : Int32,
  b : Int32,
  bh : Int32,
  ctrl : Int32,
) -> Unit {
  self.fp = true
  self.lit(code.to_uint64())
  self.op(0xa7)
  for id in [a, ah, b, bh, ctrl] {
    self.value(id)
  }
  self.with_index(0x10, if self.paged { 1 } else { 0 })
}

///|
fn Code::node(self : Code, node : @ir.Node, depth : Int32, id : Int32) -> Unit {
  match node {
    Literal(n) => self.lit(n)
    CodeAddress(n) => self.address(n)
    Parameter(i) => self.get(PARAM + i)
    Swizzle(a, ah, b) => {
      self.swizzle(a, ah, b, b)
      self.raw(b"\xfd\x1d\x00")
    }
    Shuffle(a, b, c, d, m) => {
      self.shuffle(a, b, c, d, m, m)
      self.raw(b"\xfd\x1d\x00")
    }
    PackedShift(kind, w, a, n) => {
      self.packed_shift(kind, w, a, a, n)
      self.raw(b"\xfd\x1d\x00")
    }
    Narrow(w, signed, a, b) => {
      self.narrow(w, signed, a, b, a, b)
      self.raw(b"\xfd\x1d\x00")
    }
    MoveMask(w, a, b) => {
      self.vector(a, b)
      self.with_index(
        0xfd,
        match w {
          8 => 100
          32 => 164
          _ => 196
        },
      )
      self.op(0xad)
    }
    Lanes(op, w, a, b) => {
      self.packed(op, w, a, a, b, b)
      self.raw(b"\xfd\x1d\x00")
    }
    Assist(code, a, ah, b, bh, n, m) => {
      self.lit(code.to_uint64())
      self.op(0xa7)
      for id in [a, ah, b, bh, n, m] {
        self.value(id)
      }
      self.op(0x10)
      self.assists.push(self.bytes.length())
      self.op(0)
    }
    FloatEval(code, a, ah, b, bh, ctrl) =>
      self.float_eval(code, a, ah, b, bh, ctrl)
    FloatMeta(_) => self.with_index(0x10, if self.paged { 2 } else { 1 })
    Float4(op, a, ah, b, bh, ctrl) => self.float4(op, a, ah, b, bh, ctrl)
    Float4Half(_, high) => {
      self.get(VECTOR)
      self.raw(b"\xfd\x1d")
      self.op(high.to_int())
    }
    FloatBinary(op, w, a, b) => self.float_binary(op, w, a, b)
    Int32ToDouble(a, high) => {
      self.value(a)
      if high {
        self.lit(32UL)
        self.op(0x88)
      }
      self.raw(b"\xa7\xb7\xbd")
    }
    Quotient(hi, lo, d) => self.quotient(hi, lo, d)
    SignExtend(a, w) => {
      self.value(a)
      self.op(
        match w {
          8 => 0xc2
          16 => 0xc3
          32 => 0xc4
          _ => abort("invalid sign extension")
        },
      )
    }
    Bin(op, a, b) => {
      if self.constants is Some(nodes) {
        if op == Add && a >= @ir.SLOTS && nodes[a - @ir.SLOTS] is Literal(0UL) {
          return self.value(b)
        }
        if b >= @ir.SLOTS && nodes[b - @ir.SLOTS] is Literal(n) {
          if n == 0UL && op is (Add | Sub | Xor | Or | Shr | Sar | Shl) {
            return self.value(a)
          }
          if op == And && n == 0xffffffffUL {
            self.value(a)
            return self.raw(b"\xa7\xad")
          }
          if op == Eq && n == 0UL {
            self.value(a)
            return self.raw(b"\x50\xad")
          }
        }
      }
      self.value(a)
      self.value(b)
      self.binary(op)
    }
    Select(cond, yes, no) =>
      if self.relocate is Some((base, false)) &&
        yes >= @ir.SLOTS &&
        no >= @ir.SLOTS &&
        self.constants is Some(nodes) &&
        nodes[yes - @ir.SLOTS] is CodeAddress(a) &&
        nodes[no - @ir.SLOTS] is CodeAddress(b) {
        // Select the displacement first. Both destinations have the same
        // origin and wrap to 32 bits. Reversing the arms consumes eqz
        // directly, or equality when the condition is a single-use XOR.
        self.get(ORIGIN)
        self.lit(b - base)
        self.lit(a - base)
        if cond >= @ir.SLOTS &&
          self.stack is Some(uses) &&
          uses[cond - @ir.SLOTS] == 1 &&
          nodes[cond - @ir.SLOTS] is Bin(Xor, x, y) {
          self.value(x)
          self.value(y)
          self.op(0x51)
        } else {
          self.value(cond)
          self.op(0x50)
        }
        self.raw(b"\x1b\x7c\xa7\xad")
      } else {
        self.value(yes)
        self.value(no)
        self.value(cond)
        self.raw(b"\x50\x45\x1b")
      }
    Count(kind, a) => {
      self.value(a)
      self.op(
        match kind {
          Leading | Reverse => 0x79
          Trailing | Forward => 0x7a
          Population => 0x7b
        },
      )
    }
    Bit(a, pos) => {
      self.value(a)
      if pos != 0 {
        self.lit(pos.to_uint64())
        self.op(0x88)
      }
      if pos != 63 {
        self.raw(b"\x42\x01\x83")
      }
    }
    Auxiliary(a, b, r) => {
      self.value(a)
      self.value(b)
      self.op(0x85)
      self.value(r)
      self.raw(b"\x85\x42\x04\x88\x42\x01\x83")
    }
    Overflow(a, b, r, sign, sub) => {
      self.value(a)
      self.value(b)
      self.op(0x85)
      if !sub {
        self.raw(b"\x42\x7f\x85")
      }
      self.value(a)
      self.value(r)
      self.raw(b"\x85\x83")
      self.lit(sign.to_uint64())
      self.op(0x88)
      if sign != 63 {
        self.raw(b"\x42\x01\x83")
      }
    }
    EvenParity(a) => {
      self.value(a)
      self.lit(255UL)
      self.raw(b"\x83\x7b")
      self.lit(1UL)
      self.raw(b"\x83\x50\xad")
    }
    ByteSwap(a, bits) => {
      // One byte shuffle reverses each dword or qword. Extracting an
      // i32 and widening it also clears the high half on a 32-bit BSWAP.
      self.value(a)
      self.raw(b"\xfd\x12")
      self.value(a)
      self.raw(b"\xfd\x12\xfd\x0d")
      for i in 0..<16 {
        self.op(i ^ (bits / 8 - 1))
      }
      if bits == 32 {
        self.raw(b"\xfd\x1b\x00\xad")
      } else {
        self.raw(b"\xfd\x1d\x00")
      }
    }
    Carry(a, b, m, cin) => self.carry(a, b, cin, Some(m))
    Borrow(a, b, cin) => self.carry(a, b, cin, None)
    CommitIf(cond, writes) => {
      self.value(cond)
      self.raw(b"\x50\x45\x04\x40")
      self.assign(writes)
      self.retire(1)
      if self.commit_exit {
        // An unmasked x87 result may suppress a store or TOP change.
        // Resume at the PC written above, outside this prepaid DAG.
        // A later waiting instruction delivers the pending exception.
        self.yield_if_spent(depth + 1)
        self.lit(1UL)
        self.set(STOP)
        self.with_index(0x0c, depth + 1)
      } else {
        self.with_index(0x0c, depth)
      }
      self.op(0x0b)
      self.lit(0UL)
    }
    SkipIfZero(a, next) => {
      self.value(a)
      self.raw(b"\x50\x04\x40")
      self.address(next)
      self.set(VALUE + @ir.PC)
      self.retire(1)
      self.with_index(0x0c, depth)
      self.op(0x0b)
      self.lit(0UL)
    }
    TrapIf(a, reason) => {
      self.value(a)
      self.raw(b"\x50\x45")
      self.on_fault(depth, reason, @ir.PC)
      self.lit(0UL)
    }
    Check(a, bytes, aligned, write) =>
      self.check(depth, a, bytes, aligned, write, id)
    Load(ptr, offset, bytes) => self.checked_load(ptr, offset, bytes)
  }
}

///|
fn Code::scalar_load(
  self : Code,
  ptr : Int32,
  offset : Int32,
  bytes : Int32,
  aligned~ : Bool = false,
) -> Unit {
  self.value(ptr)
  self.mem(
    match bytes {
      1 => 0x31
      2 => 0x33
      4 => 0x35
      _ => 0x29
    },
    if aligned && (offset & (bytes - 1)) == 0 {
      bytes.ctz()
    } else {
      0
    },
    offset,
  )
}

///|
fn Code::checked_load(
  self : Code,
  ptr : Int32,
  offset : Int32,
  bytes : Int32,
) -> Unit {
  let split = self.may_split(ptr, offset + bytes)
  if split {
    self.crosses(ptr, offset + bytes)
    self.raw(b"\x04\x7e")
    self.split_op(ptr, offset, bytes, None)
    self.op(0x05)
  }
  self.scalar_load(ptr, offset, bytes)
  if split {
    self.op(0x0b)
  }
}

///|
fn Code::store(self : Code, store : @ir.Store, aligned~ : Bool = false) -> Unit {
  let split = self.may_split(store.address, store.offset + store.bytes)
  if split {
    self.crosses(store.address, store.offset + store.bytes)
    self.raw(b"\x04\x40")
    self.split_op(store.address, store.offset, store.bytes, Some(store.value))
    self.op(0x05)
  }
  self.value(store.address)
  self.value(store.value)
  self.mem(
    match store.bytes {
      1 => 0x3c
      2 => 0x3d
      4 => 0x3e
      _ => 0x37
    },
    if aligned && (store.offset & (store.bytes - 1)) == 0 {
      store.bytes.ctz()
    } else {
      0
    },
    store.offset,
  )
  if split {
    self.op(0x0b)
  }
}
