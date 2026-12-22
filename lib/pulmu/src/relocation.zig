// SPDX-License-Identifier: GPL-2.0-or-later
//! A trace can bind several PE images independently. On the wire a
//! snapshot PC is (image index << 32) | RVA. Internally give each foreign
//! image a separate address range above any guest PC, with room on both
//! sides for a signed rel32. A displacement leaving an image still uses
//! the same base. Only the index and the offset reach generated Wasm.
const first: u64 = 1 << 48;
const stride: u64 = 1 << 34;

pub fn expand(image: u32, rva: u32) u64 {
    return if (image == 0) rva else first + (image - 1) * stride + rva;
}

pub fn index(pc: u64) u32 {
    const at = pc +% (1 << 31);
    if (at < first or at >= 2 * first) return 0;
    return @intCast(1 + (at - first) / stride);
}

pub fn offset(pc: u64) u64 {
    return pc -% expand(index(pc), 0);
}
