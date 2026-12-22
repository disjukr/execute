// SPDX-License-Identifier: GPL-2.0-or-later
//! A NUL scan in a self-loop. Skip a prefix of known nonzero elements,
//! then run the final scalar iteration to produce all architectural flags.
const kw = @import("kw");
const x86 = @import("decode.zig");
const ir = @import("ir.zig");

pub const Scan = struct {
    index: u4,
    base: ?u4,
    displacement: u64,
    unit: u8,
};

// cmp byte/word [base + index + disp], 0
// lea index, [index + unit]
// jne back
pub fn recognize(b: *const ir.Block, insns: []const ?x86.Insn) ?Scan {
    if (b.count != 3 or b.condition == ir.none or b.taken != b.start) return null;
    const at: usize = @intCast(b.start);
    const cmp = insns[at].?;
    const step = insns[at + cmp.raw.len].?;
    const jump = insns[at + cmp.raw.len + step.raw.len].?;
    if (cmp.kind != .cmp or cmp.dst != .address or cmp.src != .imm or cmp.src.imm != 0 or
        (cmp.size != 8 and cmp.size != 16) or jump.kind != .branch or jump.raw.op & 15 != 5) return null;
    const unit = cmp.size / 8;
    if ((16 / unit) * b.count > kw.poll_interval) return null;
    const lea = step.raw;
    if (step.kind != .lea or step.size != 64 or lea.addr_size != 64 or lea.has_sib or
        lea.mod() == 0 or lea.rmField() != step.dst.reg or lea.disp != unit) return null;
    const index = step.dst.reg;
    const mem = cmp.raw;
    if (mem.addr_size != 64 or mem.seg != 0) return null;
    var base: ?u4 = null;
    if (mem.has_sib) {
        if (mem.sib >> 6 != 0 or (mem.mod() == 0 and mem.sib & 7 == 5)) return null;
        const a: u4 = (mem.rexB() << 3) | @as(u4, @truncate(mem.sib & 7));
        const i: u4 = (mem.rexX() << 3) | @as(u4, @truncate((mem.sib >> 3) & 7));
        if (i == 4 or i == a or (a != index and i != index)) return null;
        base = if (a == index) i else a;
    } else if (mem.rmField() != index or (mem.mod() == 0 and mem.modrm & 7 == 5)) return null;
    return .{ .index = index, .base = base, .displacement = @bitCast(mem.disp), .unit = unit };
}
