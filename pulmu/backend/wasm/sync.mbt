// SPDX-License-Identifier: MIT

///|
/// Threads in a mapping share a single memory lock. A locked operation
/// holds it across both accesses, including unaligned and cross-page RMW.
/// Each ordinary access participates separately. No call or budget exit
/// may occur while held. Fault exits must release it before returning.
fn Code::acquire(self : Code) -> Unit {
  self.raw(b"\x03\x40")
  self.get(FRAME)
  self.mem(0x29, 3, (@ir.SLOTS + 2) * 8)
  // loop while i32.atomic.rmw.cmpxchg(lock, 0, 1) != 0
  self.raw(b"\x41\x00\x41\x01\xfe\x48\x02\x00\x0d\x00\x0b")
}

///|
fn Code::release(self : Code) -> Unit {
  self.get(FRAME)
  self.mem(0x29, 3, (@ir.SLOTS + 2) * 8)
  self.raw(b"\x41\x00\xfe\x17\x02\x00")
}
