// SPDX-License-Identifier: MIT

///|
/// Shared Memory64 adapter generated once and linked into the engine.
/// The only host service resolves a guest virtual page. Everything else
/// operates on the common frame or on the process's translation leases.
pub fn engine_adapter(maximum : UInt64) -> Bytes {
  let m = Code::new()
  m.raw(b"\x00asm\x01\x00\x00\x00")
  let types = Code::new()
  types.op(6)
  types.raw(b"\x60\x02\x7e\x7f\x01\x7e") // page
  types.raw(b"\x60\x02\x7e\x7e\x01\x7e") // probe
  types.raw(b"\x60\x04\x7e\x7e\x7f\x7e\x01\x7e") // transfer
  types.raw(b"\x60\x03\x7e\x7e\x7e\x02\x7e\x7e") // scalar
  types.raw(b"\x60\x03\x7e\x7e\x7b\x02\x7b\x7e") // vector
  types.raw(b"\x60\x05\x7e\x7e\x7e\x7f\x7f\x02\x7e\x7e") // split scalar
  m.op(1)
  m.payload(types)
  let imports = Code::new()
  imports.op(9)
  imports.raw(b"\x03env\x04page\x00\x00")
  imports.raw(b"\x06memory\x0bcachedSplit\x00\x05")
  imports.raw(b"\x03env\x05trace\x03\x7f\x00")
  imports.raw(b"\x03env\x0cepochAddress\x03\x7e\x00")
  imports.raw(b"\x03env\x09tagOffset\x03\x7f\x00")
  imports.raw(b"\x03env\x07sharing\x03\x7f\x00")
  imports.raw(b"\x03env\x04sole\x03\x7f\x00")
  imports.raw(b"\x03env\x08lowPages\x03\x7e\x00")
  imports.memory(maximum)
  m.op(2)
  m.payload(imports)
  let funcs = Code::new()
  funcs.raw(b"\x20\x01\x02")
  for _ in 0..<3 {
    for i in 0..<10 {
      funcs.op(if i < 8 { 3 } else { 4 })
    }
  }
  m.op(3)
  m.payload(funcs)
  m.move_globals()
  let exports = Code::new()
  exports.op(29 + MOVE_COUNTERS)
  exports.raw(b"\x06memory\x02\x00\x07cpuPage\x00\x00")
  exports.raw(b"\x05trace\x03\x00\x0cepochAddress\x03\x01")
  exports.raw(b"\x09tagOffset\x03\x02\x07sharing\x03\x03")
  exports.raw(b"\x08cpuProbe\x00\x02\x0dtransferFrame\x00\x03")
  for i in 0..<10 {
    exports.raw(b"\x02m")
    exports.op(48 + i)
    exports.with_index(0, 4 + i)
    exports.raw(b"\x02t")
    exports.op(48 + i)
    exports.with_index(0, 24 + i)
  }
  exports.raw(b"\x09exclusive")
  exports.with_index(3, MOVE_EXCLUSIVE)
  exports.move_exports()
  m.op(7)
  m.payload(exports)
  let bodies = Code::new()
  bodies.op(32)
  bodies.payload(probe_page(RUNTIME_TAGS))
  bodies.payload(register_transfer(RUNTIME_TAGS))
  for trace in [false, true] {
    for i in 0..<10 {
      bodies.payload(
        move_access(
          i,
          RUNTIME_TAGS,
          trace,
          measured=if trace { -1 } else { 14 + i },
        ),
      )
    }
  }
  // Only private Tier 0 calls can use a sole-thread lease. The public
  // m0..m9 imports always retain the configured synchronization policy.
  for i in 0..<10 {
    bodies.payload(move_access(i, RUNTIME_TAGS, true, sole=true))
  }
  m.op(10)
  m.payload(bodies)
  Bytes::from_array(m.bytes[:])
}

///|
/// The complete Tier 0 uses the entry type of a translated body. A
/// single borrowed pointer and a word count describe each cached block.
/// Prepared operands stay in private memory, independently of frame
/// rebinding or guest address translation.
pub fn engine_tier0(maximum : UInt64) -> Bytes {
  let m = Code::new()
  m.raw(b"\x00asm\x01\x00\x00\x00")
  let types = Code::new()
  types.op(12)
  types.entry_type()
  types.raw(b"\x60\x04\x7e\x7e\x7e\x7f\x01\x7e") // plan
  types.raw(b"\x60\x02\x7e\x7e\x01\x7e") // probe
  types.raw(b"\x60\x03\x7e\x7e\x7e\x00") // finish
  types.raw(b"\x60\x03\x7e\x7e\x7e\x02\x7e\x7e") // scalar
  types.raw(b"\x60\x03\x7e\x7e\x7b\x02\x7b\x7e") // vector
  types.raw(b"\x60\x06\x7f\x7e\x7e\x7e\x7e\x7e\x01\x7e") // sse
  types.raw(b"\x60\x00\x01\x7e") // upper, status
  types.raw(b"\x60\x04\x7e\x7e\x7f\x7e\x01\x7e") // transfer
  types.raw(b"\x60\x03\x7e\x7e\x7f\x01\x7e") // bound handler
  types.raw(b"\x60\x04\x7e\x7e\x7e\x7e\x01\x7f") // x87 arithmetic
  types.raw(b"\x60\x03\x7e\x7f\x7e\x01\x7e") // directed PC=24
  m.op(1)
  m.payload(types)
  let imports = Code::new()
  imports.op(25)
  imports.raw(b"\x08dispatch\x09leaseTags\x03\x7f\x01")
  imports.raw(b"\x03env\x08lowPages\x03\x7e\x00")
  imports.raw(b"\x07adapter\x05trace\x03\x7f\x00")
  imports.raw(b"\x07adapter\x07sharing\x03\x7f\x00")
  imports.raw(b"\x06engine\x09planBlock\x00\x01")
  imports.raw(b"\x06engine\x0eexecuteDecoded\x00\x09")
  imports.raw(b"\x06engine\x0bfinishBlock\x00\x03")
  for i in 0..<10 {
    imports.raw(b"\x07adapter\x02t")
    imports.op(48 + i)
    imports.with_index(0, if i < 8 { 4 } else { 5 })
  }
  imports.raw(b"\x06engine\x08frameSse\x00\x06")
  imports.raw(b"\x06engine\x0bhandlerHigh\x00\x07")
  imports.raw(b"\x06engine\x09sseStatus\x00\x07")
  imports.raw(b"\x07adapter\x0dtransferFrame\x00\x08")
  imports.raw(b"\x07adapter\x08cpuProbe\x00\x02")
  imports.raw(b"\x06engine\x0dhandlerSingle\x00\x0b")
  imports.memory(maximum, adapter=true)
  imports.raw(b"\x06engine\x05state\x02\x00\x01")
  m.op(2)
  m.payload(imports)
  // Entry, REP, sorted pair acquisition and x87 math. Export only the entry.
  m.raw(b"\x03\x05\x04\x00\x09\x04\x0a\x07\x05\x01\x01f\x00\x13")
  let bodies = Code::new()
  bodies.op(4)
  bodies.payload(tier0_loop())
  bodies.payload(tier0_repeat32())
  bodies.payload(lock_pair(true))
  bodies.payload(tier0_x87_arithmetic())
  m.op(10)
  m.payload(bodies)
  Bytes::from_array(m.bytes[:])
}
