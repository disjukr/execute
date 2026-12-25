// SPDX-License-Identifier: MIT

///|
/// Shared Memory64 adapter generated once and linked into the engine.
/// The only host service resolves a guest virtual page. Everything else
/// operates on the common frame or on the process's translation leases.
pub fn engine_adapter(maximum : UInt64) -> Bytes {
  let m = Code::new()
  m.raw(b"\x00asm\x01\x00\x00\x00")
  let types = Code::new()
  types.op(5)
  types.raw(b"\x60\x02\x7e\x7f\x01\x7e") // page
  types.raw(b"\x60\x02\x7e\x7e\x01\x7e") // probe
  types.raw(b"\x60\x04\x7e\x7e\x7f\x7e\x01\x7e") // transfer
  types.raw(b"\x60\x03\x7e\x7e\x7e\x02\x7e\x7e") // scalar
  types.raw(b"\x60\x03\x7e\x7e\x7b\x02\x7b\x7e") // vector
  m.op(1)
  m.payload(types)
  let imports = Code::new()
  imports.op(6)
  imports.raw(b"\x03env\x04page\x00\x00")
  imports.raw(b"\x03env\x05trace\x03\x7f\x00")
  imports.raw(b"\x03env\x0cepochAddress\x03\x7e\x00")
  imports.raw(b"\x03env\x09tagOffset\x03\x7f\x00")
  imports.raw(b"\x03env\x07sharing\x03\x7f\x00")
  imports.memory(maximum)
  m.op(2)
  m.payload(imports)
  let funcs = Code::new()
  funcs.raw(b"\x16\x01\x02")
  for _ in 0..<2 {
    for i in 0..<10 {
      funcs.op(if i < 8 { 3 } else { 4 })
    }
  }
  m.op(3)
  m.payload(funcs)
  m.move_globals(true, engine=true)
  let exports = Code::new()
  exports.op(14 + MOVE_COUNTERS)
  exports.raw(b"\x06memory\x02\x00\x07cpuPage\x00\x00")
  exports.raw(b"\x08cpuProbe\x00\x01\x0dtransferFrame\x00\x02")
  for i in 0..<10 {
    exports.raw(b"\x02m")
    exports.op(48 + i)
    exports.with_index(0, 3 + i)
  }
  exports.move_exports()
  m.op(7)
  m.payload(exports)
  let bodies = Code::new()
  bodies.op(22)
  bodies.payload(probe_page(RUNTIME_TAGS))
  bodies.payload(register_transfer(RUNTIME_TAGS, direct=true, configured=true))
  for trace in [false, true] {
    for i in 0..<10 {
      bodies.payload(
        move_access(
          i,
          RUNTIME_TAGS,
          trace,
          measured=if trace { -1 } else { 13 + i },
          configured=true,
        ),
      )
    }
  }
  m.op(10)
  m.payload(bodies)
  Bytes::from_array(m.bytes[:])
}
