// SPDX-License-Identifier: MIT

///|
/// Prefix a four-instruction countdown with full vectors. Leave the
/// last scalar trip in the original SSA, using its already sampled
/// operand. One generation check covers every lane and the scalar tail.
/// All guest state is untouched on contention or insufficient room.
fn Code::reduce_array(
  c : Code,
  plan : @optimize.Mixed,
  reduction : @optimize.Reduction,
) -> Unit {
  let width = plan.stride
  let lanes = 16 / width
  fn narrow(bits : Int32) -> Unit {
    if bits == 32 {
      c.raw(b"\xa7\xad")
    }
  }
  // Reduce the element limit in ITERATIONS using an unsigned minimum.
  fn restrict() -> Unit {
    c.tee(REMAINDER)
    c.get(ITERATIONS)
    c.get(REMAINDER)
    c.get(ITERATIONS)
    c.raw(b"\x54\x1b")
    c.set(ITERATIONS)
  }
  c.value(reduction.counter)
  c.raw(b"\x42\x01\x7d")
  narrow(reduction.counter_bits)
  c.set(ITERATIONS)
  c.get(FUEL)
  c.get(LOOP_LIMIT)
  c.raw(b"\x7d\x42\x02\x88")
  restrict()
  c.lit((4096 - width).to_uint64())
  c.get(SAVED_PTR)
  c.op(0x7d)
  c.lit(width.ctz().to_uint64())
  c.op(0x88)
  restrict()
  c.get(ITERATIONS)
  c.lit(0UL - lanes.to_uint64())
  c.op(0x83)
  c.tee(ITERATIONS)
  c.raw(b"\x50\x0d\x00")
  c.get(ITERATIONS)
  c.lit(width.ctz().to_uint64())
  c.op(0x86)
  c.tee(QUOTIENT)
  c.get(SAVED_PTR)
  c.op(0x7c)
  c.set(REMAINDER)
  c.raw(b"\x42\x00\xfd\x12")
  c.set(VECTOR_SOURCE)
  c.raw(b"\x03\x40")
  c.get(VECTOR_SOURCE)
  c.get(FIRST)
  c.get(SAVED_PTR)
  c.raw(b"\x7c\xfd\x00")
  c.op(width.ctz())
  c.op(0)
  c.with_index(
    0xfd,
    if reduction.op is Xor {
      81
    } else if width == 4 {
      174
    } else {
      206
    },
  )
  c.set(VECTOR_SOURCE)
  c.get(SAVED_PTR)
  c.raw(b"\x42\x10\x7c")
  c.tee(SAVED_PTR)
  c.get(REMAINDER)
  c.raw(b"\x52\x0d\x00\x0b")
  c.get(FIRST)
  c.get(SAVED_PTR)
  c.op(0x7c)
  c.mem(if width == 4 { 0x35 } else { 0x29 }, width.ctz(), 0)
  c.set(CARRY_OUT)
  c.end_sample(word=LOCK_LOW, generation=STAMP)
  c.raw(b"\x45\x0d\x00")
  // Addition and subtraction both sum the vector lanes. Only the final
  // combination with the scalar accumulator needs the subtraction sign.
  c.value(reduction.accumulator)
  for i in 0..<lanes {
    c.get(VECTOR_SOURCE)
    if width == 4 {
      c.raw(b"\xfd\x1b")
      c.op(i)
      c.op(0xad)
    } else {
      c.raw(b"\xfd\x1d")
      c.op(i)
    }
    c.op(
      match reduction.op {
        Add => 0x7c
        Sub => 0x7d
        _ => 0x85
      },
    )
  }
  narrow(width * 8)
  c.set(VALUE + reduction.accumulator)
  c.value(plan.base)
  c.get(QUOTIENT)
  c.op(0x7c)
  c.set(VALUE + plan.base)
  c.value(reduction.counter)
  c.get(ITERATIONS)
  c.op(0x7d)
  narrow(reduction.counter_bits)
  c.set(VALUE + reduction.counter)
  c.get(FUEL)
  c.get(ITERATIONS)
  c.raw(b"\x42\x02\x86\x7d")
  c.set(FUEL)
}
