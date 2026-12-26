// SPDX-License-Identifier: MIT

///|
test "every instruction prototype fits the handler check buffer" {
  let catalog = prototypes()
  let mut count = 0
  for key, form in catalog.forms {
    let (ins, wide) = form
    assert_eq(@handler.bind(catalog.args, ins, BASE_PC, wide), key)
    let step = @ir.lift(ins, BASE_PC, long_mode=wide)
    let mut checks = 0
    for node in step.nodes {
      if node is Check(_, _, _, _) {
        checks += 1
      }
    }
    assert_true(checks <= @handler.MAX_CHECKS)
    if !(ins.op is StackAll(_)) {
      assert_true(checks <= 2)
    }
    let body : Body = { ins, step, pointers: {}, }
    assert_true(body.emit().length() > 0)
    assert_eq(body.pointers.length(), checks)
    count += 1
  }
  assert_true(count >= 1000)
}

///|
test "real ModR/M groups, prefixes, and VEX maps have generated forms in both modes" {
  let catalog = prototypes()
  let missing : Map[UInt64, Bytes] = Map([])
  fn check(bytes : Bytes, wide : Bool) -> Unit {
    let ins = @x86.decode(bytes, 0, long_mode=wide) catch { _ => return }
    let key = @handler.bind(catalog.args, ins, 0x1234UL, wide)
    if !catalog.forms.contains(key) && !missing.contains(key) {
      missing[key] = bytes
    }
  }
  fn sweep(prefix : Bytes, wide : Bool) -> Unit {
    let data = Array::make(15, b'\xa5')
    for i, b in prefix {
      data[i] = b
    }
    let k = prefix.length()
    for opcode in 0..<256 {
      data[k] = opcode.to_byte()
      for group in 0..<8 {
        for modrm in [0x00, 0x44, 0xc0, 0xc1, 0xc4, 0xc7] {
          data[k + 1] = (modrm | (group << 3)).to_byte()
          check(Bytes::from_array(data[:]), wide)
        }
      }
    }
  }
  for wide in [true, false] {
    for
      p in [
        b"", b"\x66", b"\xf2", b"\xf3", b"\x67", b"\x65\xf3", b"\x48", b"\x66\x48",
        b"\xf2\x48", b"\xf3\x48", b"\x66\xf2", b"\x66\xf3",
      ] {
      for map in [b"", b"\x0f", b"\x0f\x38", b"\x0f\x3a"] {
        sweep(p + map, wide)
      }
    }
    for map in [0xe1, 0xe2] {
      for prefix in 0x78..<0x80 {
        sweep(Bytes::from_array([0xc4, map.to_byte(), prefix.to_byte()]), wide)
      }
    }
  }
  for key, bytes in missing {
    println(
      "Missing handler key \{key}, prefix \{bytes[0]} \{bytes[1]} \{bytes[2]} \{bytes[3]} \{bytes[4]}",
    )
  }
  assert_eq(missing.length(), 0)
}
