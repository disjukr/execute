// SPDX-License-Identifier: MIT

///|
let memory : Ref[@interpreter.Bus?] = Ref(None)

///|
let pages : Map[UInt64, @ir.Image] = Map([])

///|
/// Only the original MoonBit CPU reads these pages. It runs without
/// preparation, compiled links or promotion hooks.
#export_name("bind")
pub fn bind(
  frame : UInt64,
  shared : Bool,
  versioned : Bool,
  page : FuncRef[(UInt64, Int32) -> UInt64],
  load : FuncRef[(UInt64, Int32) -> UInt64],
  store : FuncRef[(UInt64, Int32, UInt64) -> UInt64],
  sync : FuncRef[(UInt64, Int32) -> UInt64],
  restore : FuncRef[(UInt64, FixedArray[UInt64], Int32) -> Unit],
  save : FuncRef[(UInt64, FixedArray[UInt64], Int32, UInt64, UInt64) -> Unit],
) -> Unit {
  let bus : @interpreter.Bus = {
    frame,
    shared,
    versioned,
    page,
    load,
    store,
    sync,
    restore,
    save,
    copies: None,
    access: None,
    transfer: None,
    packed: None,
    probe: None,
    heat: None,
  }
  memory.val = Some(bus)
  session.cpu = @interpreter.Cpu::new(0UL, 0, bus=Some(bus))
}

///|
#export_name("bindFrame")
pub fn bind_frame(frame : UInt64) -> Unit {
  memory.val.unwrap().frame = frame
}

///|
#export_name("clearPages")
pub fn clear_pages() -> Unit {
  pages.clear()
  session.cpu.discard_decodes()
}

///|
#export_name("keepPage")
pub fn keep_page() -> Unit {
  pages[session.image.base] = session.image
}

///|
#export_name("runPage")
pub fn run_page(base : UInt64, budget : UInt64) -> UInt64 {
  let bus = memory.val.unwrap()
  let cpu = session.cpu
  cpu.restore(bus)
  let n = cpu.run(pages[base], budget)
  cpu.save(bus, reason(cpu.stop), fault_address(cpu.stop))
  n
}
