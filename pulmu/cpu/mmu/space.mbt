// SPDX-License-Identifier: MIT

///|
pub const READ = 1

///|
pub const WRITE = 2

///|
pub const EXECUTE = 4

///|
pub const MISS = 0xffffffffffffffffUL

///|
pub const PAGE_MASK = 0xfffffffffffff000UL

///|
/// A mapping contains offsets in the host's linear memory. Permissions
/// apply to virtual pages. Multiple pages may refer to the same frame.
priv struct Page {
  frame : UInt64
  permissions : Int32
}

///|
pub struct Space {
  priv pages : Map[UInt64, Page]
  priv executable : Map[UInt64, Int32]
  priv mut generation : UInt64
}

///|
pub fn Space::new() -> Space {
  { pages: Map([]), executable: Map([]), generation: 0UL, }
}

///|
pub fn Space::map(
  self : Space,
  va : UInt64,
  frame : UInt64,
  permissions : Int32,
) -> Bool {
  if ((va | frame) & 4095UL) != 0UL || permissions < 0 || permissions > 7 {
    return false
  }
  if self.pages.get(va) is Some(old) && (old.permissions & EXECUTE) != 0 {
    let count = self.executable[old.frame]
    if count == 1 {
      self.executable.remove(old.frame)
    } else {
      self.executable[old.frame] = count - 1
    }
  }
  if permissions == 0 {
    self.pages.remove(va)
  } else {
    self.pages[va] = { frame, permissions, }
    if (permissions & EXECUTE) != 0 {
      let count = self.executable.get(frame).unwrap_or(0)
      self.executable[frame] = count + 1
    }
  }
  self.generation += 1UL
  true
}

///|
pub fn Space::page(self : Space, address : UInt64, access : Int32) -> UInt64 {
  match self.pages.get(address & PAGE_MASK) {
    Some(p) if (p.permissions & access) == access => p.frame
    _ => MISS
  }
}

///|
pub fn Space::epoch(self : Space) -> UInt64 {
  self.generation
}

///|
/// A write through a non-executable alias must invalidate executable
/// snapshots too. The caller ends the current region after committing it.
pub fn Space::written(self : Space, physical : UInt64) -> Bool {
  if self.executable.contains(physical & PAGE_MASK) {
    self.generation += 1UL
    true
  } else {
    false
  }
}

///|
/// Validate all pages before modifying any byte. Return the first byte
/// that cannot be accessed, including the second page of a split operand.
pub fn Space::fault(
  self : Space,
  addr : UInt64,
  bytes : Int32,
  access : Int32,
) -> UInt64? {
  if bytes <= 0 || addr > MISS - (bytes - 1).to_uint64() {
    return Some(addr)
  }
  let mut left = bytes
  let mut cursor = addr
  while left > 0 {
    if self.page(cursor, access) == MISS {
      return Some(cursor)
    }
    let n = @bounds.first_span(
      cursor.to_int() & 4095,
      if left > 4096 {
        4096
      } else {
        left
      },
    )
    left -= n
    cursor += n.to_uint64()
  }
  None
}
