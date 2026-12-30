// SPDX-License-Identifier: MIT

///|
/// Keep the call site's PC in the frame while the callee is running.
/// A split access or a failed floating-point guard uses the entry PC
/// as its owner. A continuation without such observers can receive the
/// committed PC as an ordinary scalar, including on a zero-work exit.
fn local_resume_pc(b : @cfg.Block) -> Bool {
  b.steps.all(s => {
    s.event is None && !s.barrier && s.x87 is None && stack_pure(s)
  })
}

///|
/// Only the shared leaf has a PC result. Its status follows the scalar
/// result slots and precedes any delayed flag recipe. No reserved PC,
/// count bit or implicit result can turn an exception into a normal RET.
fn CallSignature::returns_stop(sig : CallSignature) -> Bool {
  sig.gives(@ir.PC)
}

///|
fn Code::returning_stop(c : Code) -> Bool {
  c.role is Private(sig) && sig.returns_stop()
}

///|
/// An exceptional leaf has already saved its non-trivial fault word.
/// External entry and interrupted direct calls both use this arm.
/// A successful consumer instead publishes its own status and fault.
fn Code::publish_status(c : Code, sig : CallSignature, base : Int32) -> Unit {
  guard sig.returns_stop() else { return }
  let slot = base + sig.results.length()
  c.get(FRAME)
  c.with_index(0x20, slot)
  c.mem(0x37, 3, @ir.SLOTS * 8)
  c.with_index(0x20, slot)
  c.lit(1UL)
  c.raw(b"\x51\x04\x40")
  c.get(FRAME)
  c.lit(0UL)
  c.mem(0x37, 3, (@ir.SLOTS + 1) * 8)
  c.op(0x0b)
}

///|
fn Code::save_boundary(c : Code) -> Unit {
  if c.returning_stop() {
    c.get(STOP)
    c.lit(1UL)
    c.raw(b"\x52\x04\x40")
    c.save(@ir.SLOTS + 1, FAULT)
    c.op(0x0b)
  } else if !(c.role is Sending(sig) && sig.returns_stop()) {
    c.save(@ir.SLOTS, STOP)
    c.save(@ir.SLOTS + 1, FAULT)
  }
}
