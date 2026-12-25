// SPDX-License-Identifier: MIT

///|
/// Generate direct Wasm expressions for all general instruction ops.
/// The labels and operands come from the same schema as the encoder.
fn handler(op : Int32) -> String {
  fn value(field : Int32) -> String {
    "(call $arg (local.get $frame) (local.get $base) (i32.load16_u $state offset=\{field * 2} (local.get $p)))"
  }
  let a = value(1)
  let b = value(2)
  let c = value(3)
  let d = value(4)
  let e = value(5)
  let f = value(6)
  let literal = "(i64.load $state offset=16 (local.get $p))"
  let width = "(i32.load8_u $state offset=1 (local.get $p))"
  let shift = "(i64.extend_i32_u \{width})"
  let kind = "(i32.load16_u $state offset=14 (local.get $p))"
  let second = "(i32.load16_u $state offset=4 (local.get $p))"
  let ptr = "(call $temp (local.get $base) (i32.load16_u $state offset=2 (local.get $p)))"
  let result = match op {
    @micro.LITERAL => literal
    @micro.COPY => a
    @micro.ADD => "(i64.add \{a} \{b})"
    @micro.MUL => "(i64.mul \{a} \{b})"
    @micro.SUB => "(i64.sub \{a} \{b})"
    @micro.AND => "(i64.and \{a} \{b})"
    @micro.OR => "(i64.or \{a} \{b})"
    @micro.XOR => "(i64.xor \{a} \{b})"
    @micro.SHL => "(i64.shl \{a} \{b})"
    @micro.SHR => "(i64.shr_u \{a} \{b})"
    @micro.SAR => "(i64.shr_s \{a} \{b})"
    @micro.EQ => "(i64.extend_i32_u (i64.eq \{a} \{b}))"
    @micro.LT => "(i64.extend_i32_u (i64.lt_u \{a} \{b}))"
    @micro.SELECT => "(select \{c} \{b} (i64.eqz \{a}))"
    @micro.BIT => "(i64.and (i64.shr_u \{a} \{shift}) (i64.const 1))"
    @micro.PARITY =>
      "(i64.and (i64.xor (i64.popcnt (i64.and \{a} (i64.const 255))) (i64.const 1)) (i64.const 1))"
    @micro.AUX =>
      "(i64.and (i64.shr_u (i64.xor (i64.xor \{a} \{b}) \{c}) (i64.const 4)) (i64.const 1))"
    @micro.OVERFLOW =>
      "(i64.and (i64.shr_u (i64.and (i64.xor (i64.xor \{a} \{b}) \{literal}) (i64.xor \{a} \{c})) \{shift}) (i64.const 1))"
    @micro.CLZ => "(i64.clz \{a})"
    @micro.CTZ => "(i64.ctz \{a})"
    @micro.POPCNT => "(i64.popcnt \{a})"
    @micro.SIGN_EXTEND => "(i64.shr_s (i64.shl \{a} \{shift}) \{shift})"
    @micro.QUOTIENT | @micro.CARRY | @micro.BORROW | @micro.SWIZZLE =>
      "(call $triple (local.get $op) \{a} \{b} \{c} \{literal})"
    @micro.BSWAP | @micro.DOUBLE =>
      "(call $pair (local.get $op) \{width} \{kind} \{a} (i64.const 0))"
    @micro.BINARY_FLOAT
    | @micro.NARROW
    | @micro.MOVE_MASK
    | @micro.PACKED_SHIFT
    | @micro.LANES => "(call $pair (local.get $op) \{width} \{kind} \{a} \{b})"
    @micro.ASSIST => "(call $assist \{kind} \{a} \{b} \{c} \{d} \{e} \{f})"
    @micro.FLOAT =>
      "(call $fp (i32.wrap_i64 \{literal}) \{a} \{b} \{c} \{d} \{e})"
    @micro.META => "(call $meta)"
    @micro.FLOAT4 => "(call $float4 \{kind} \{a} \{b} \{c} \{d} \{e})"
    @micro.LOW => "(call $low)"
    @micro.HIGH => "(call $high)"
    @micro.SHUFFLE => "(call $shuffle \{a} \{b} \{c} \{d} \{literal})"
    @micro.SKIP =>
      return (
        $| (if (i64.eqz \{a})
        $|   (then
        $|     (i64.store $guest offset=\{@ir.PC * 8} (local.get $frame) \{literal})
        $|     (br $done)))
        $| (br $next)
      )
    @micro.TRAP =>
      return (
        $| (if (i64.ne \{a} (i64.const 0))
        $|   (then
        $|     (i64.store $guest offset=\{(@ir.SLOTS + 1) * 8} (local.get $frame)
        $|       (i64.load $guest offset=\{@ir.PC * 8} (local.get $frame)))
        $|     (local.set $stop \{kind})
        $|     (local.set $retired (i32.const 0))
        $|     (br $done)))
        $| (br $next)
      )
    @micro.CHECK =>
      return (
        $| (local.set $err (call $check (local.get $frame) \{a} \{second} \{kind} (local.get $out)))
        $| (br_if $next (i32.eqz (local.get $err)))
        $| (local.set $stop (local.get $err))
        $| (br_if $next (i32.eq (local.get $stop) (i32.const 9)))
        $| (local.set $retired (i32.const 0))
        $| (br $done)
      )
    @micro.LOAD =>
      "(call $read (local.get $frame) \{ptr} \{second} \{width} (local.get $locked))"
    @micro.STORE =>
      return (
        $| (call $write (local.get $frame) \{ptr} \{second} \{width} (local.get $locked) \{c})
        $| (br $next)
      )
    @micro.COMMIT =>
      return (
        $| (i64.store $guest (i64.add (local.get $frame)
        $|   (i64.shl (i64.extend_i32_u \{second}) (i64.const 3))) \{a})
        $| (br $next)
      )
    @micro.END =>
      return (
        $| (if \{kind} (then (local.set $stop \{kind})))
        $| (br $done)
      )
    _ => abort("missing instruction handler")
  }
  "(br $value \{result})"
}

///|
#export_name("micro")
pub fn micro() -> Int32 {
  let w = StringBuilder()
  w.write_string(
    (
      $| (func $temp (param $base i32) (param $i i32) (result i32)
      $|   (i32.add (local.get $base) (i32.mul (local.get $i) (i32.const \{@micro.STRIDE}))))
      $| (func $arg (param $frame i64) (param $base i32) (param $i i32) (result i64)
      $|   (if (i32.lt_u (local.get $i) (i32.const \{@ir.SLOTS}))
      $|     (then (return (i64.load $guest (i64.add (local.get $frame)
      $|       (i64.shl (i64.extend_i32_u (local.get $i)) (i64.const 3)))))))
      $|   (i64.load $state (call $temp (local.get $base) (local.get $i))))
      $| (func (export "microRun") (param $frame i64) (param $p i32) (param $out i32) (result i64)
      $|   (local $op i32) (local $base i32) (local $locked i32) (local $err i32)
      $|   (local $retired i32) (local $stop i32)
      $|   (local.set $retired (i32.const 1))
      $|   (local.set $base (i32.sub (local.get $out) (i32.const \{@ir.SLOTS * @micro.STRIDE})))
      $|   (local.set $locked (i32.load $state (local.get $p)))
      $|   (if (i32.and (local.get $locked) (i32.const 2)) (then (atomic.fence)))
      $|   (local.set $p (i32.add (local.get $p) (i32.const 8)))
      $|   (i64.store $guest offset=\{(@ir.SLOTS + 1) * 8} (local.get $frame) (i64.const 0))
      $|   (block $done
      $|     (loop $dispatch
      $|       (local.set $op (i32.load8_u $state (local.get $p)))
      $|       (block $next
      $|         (local.get $out)
      $|         (block $value (result i64)
      $|           (block $invalid
    ),
  )
  for i in 0..<@micro.COUNT {
    w.write_string("(block $case\{@micro.COUNT - i - 1}\n")
  }
  w.write_string("(br_table ")
  for i in 0..<@micro.COUNT {
    w.write_string("$case\{i} ")
  }
  w.write_string("$invalid (local.get $op))\n")
  for i in 0..<@micro.COUNT {
    w.write_string(")\n")
    w.write_string(handler(i))
    w.write_string("\n")
  }
  w.write_string(
    (
      $|           ) unreachable)
      $|         i64.store $state)
      $|       (local.set $p (i32.add (local.get $p) (i32.const \{@micro.WORDS * 8})))
      $|       (local.set $out (i32.add (local.get $out) (i32.const \{@micro.STRIDE})))
      $|       (br $dispatch)))
      $|   (if (local.get $locked) (then (call $release)))
      $|   (i64.extend_i32_u (i32.or (i32.shl (local.get $stop) (i32.const 1)) (local.get $retired))))
    ),
  )
  component.val = @utf8.encode(w.to_string())
  component.val.length()
}
