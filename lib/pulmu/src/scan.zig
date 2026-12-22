// SPDX-License-Identifier: GPL-2.0-or-later
//! Skip a proved prefix of a read-only scan. The next scalar iteration
//! overwrites all skipped temporaries and flags before they can be observed.
const kw = @import("kw");
const x86 = @import("decode.zig");
const ir = @import("ir.zig");
const Insn = x86.Insn;

pub const Scan = struct {
    index: u4,
    base: ?u4 = null,
    displacement: u64 = 0,
    unit: u8,
    right: ?u4 = null,
    needle: ?u4 = null,
    limit: ?u4 = null,
    remaining: ?u4 = null,

    pub fn indexed(s: Scan) bool {
        return s.limit != null and s.right == null;
    }
    pub fn testNul(s: Scan) bool {
        return s.indexed() or (s.limit == null and (s.needle == null or s.remaining == null));
    }
    pub fn keepSample(s: Scan) bool {
        return (s.right != null or s.needle != null) and s.testNul();
    }

    pub fn lanes(s: Scan) u8 {
        return if (s.lap() == 3) 16 / s.unit else 8;
    }
    pub fn lap(s: Scan) u8 {
        if (s.remaining != null or s.indexed()) return 5;
        return if (s.needle != null) 6 else if (s.right == null) 3 else 7;
    }
};

pub fn recognize(b: *const ir.Block, insns: []const ?Insn) ?Scan {
    if (b.condition == ir.none) return null;
    const scan = switch (b.count) {
        2 => counted(b, insns),
        3 => if (b.taken == b.start) nul(b, insns) else search(b, insns) orelse bounded(b, insns),
        5 => strings(b, insns),
        6 => search(b, insns),
        else => null,
    } orelse return null;
    if (scan.lanes() * scan.lap() > kw.poll_interval) return null;
    return scan;
}

fn sibBase(i: Insn, index: u4) ?u4 {
    const mem = i.raw;
    if (!mem.has_sib or mem.sib >> 6 != 0 or (mem.mod() == 0 and mem.sib & 7 == 5)) return null;
    const a: u4 = (mem.rexB() << 3) | @as(u4, @truncate(mem.sib & 7));
    const r: u4 = (mem.rexX() << 3) | @as(u4, @truncate((mem.sib >> 3) & 7));
    if (r == 4 or r == a or (a != index and r != index)) return null;
    return if (a == index) r else a;
}

// cmp byte/word [base + index + disp], 0
// lea index, [index + unit]
// jne back
fn nul(b: *const ir.Block, insns: []const ?Insn) ?Scan {
    if (b.count != 3) return null;
    const at: usize = @intCast(b.start);
    const cmp = insns[at].?;
    const step = insns[at + cmp.raw.len].?;
    const jump = insns[at + cmp.raw.len + step.raw.len].?;
    if (cmp.kind != .cmp or cmp.dst != .address or cmp.src != .imm or cmp.src.imm != 0 or
        (cmp.size != 8 and cmp.size != 16) or jump.kind != .branch or jump.raw.op & 15 != 5) return null;
    const unit = cmp.size / 8;
    const lea = step.raw;
    if (step.kind != .lea or step.size != 64 or lea.addr_size != 64 or lea.has_sib or
        lea.mod() == 0 or lea.rmField() != step.dst.reg or lea.disp != unit) return null;
    const index = step.dst.reg;
    const mem = cmp.raw;
    if (mem.addr_size != 64 or mem.seg != 0) return null;
    var base: ?u4 = null;
    if (mem.has_sib) {
        base = sibBase(cmp, index) orelse return null;
    } else if (mem.rmField() != index or (mem.mod() == 0 and mem.modrm & 7 == 5)) return null;
    return .{ .index = index, .base = base, .displacement = @bitCast(mem.disp), .unit = unit };
}

fn sequence(comptime n: usize, insns: []const ?Insn, start: u64) ?[n]Insn {
    var result: [n]Insn = undefined;
    var pc = start;
    for (&result) |*i| {
        if (pc >= insns.len) return null;
        i.* = insns[@intCast(pc)] orelse return null;
        pc += i.raw.len;
    }
    return result;
}

fn branch(i: Insn, cc: u4) bool {
    return i.kind == .branch and i.raw.op & 15 == cc;
}

fn add(i: Insn, unit: u64) ?u4 {
    if (i.kind != .add or i.size != 64 or i.dst != .reg or i.src != .imm or i.src.imm != unit) return null;
    return i.dst.reg;
}

fn low(i: Insn, op: x86.Operand, r: u4) bool {
    return op == .reg and op.reg == r and (i.size != 8 or i.raw.has_rex or r < 4 or r >= 8);
}

fn plain(i: Insn) bool {
    return i.raw.seg == 0 and i.raw.addr_size == 64 and i.raw.disp == 0;
}

fn pointer(i: Insn, r: u4) bool {
    return plain(i) and !i.raw.has_sib and i.raw.rmField() == r and !(i.raw.mod() == 0 and i.raw.modrm & 7 == 5);
}

// cmp [ptr],needle / je found / add ptr,unit / add count,-1 / jne back
// cmp [base + index*2],0 / je found / add index,1 / cmp end,index / jne back
// In the counted byte search, NUL is ordinary data. Check the remaining
// count before a wider read, even on a page that is entirely accessible.
fn counted(b: *const ir.Block, insns: []const ?Insn) ?Scan {
    const i = sequence(5, insns, b.start) orelse return null;
    const cmp = i[0];
    if (cmp.kind != .cmp or cmp.dst != .address or (cmp.size != 8 and cmp.size != 16) or
        !branch(i[1], 4) or !branch(i[4], 5) or i[4].target != b.start) return null;
    const unit = cmp.size / 8;
    if (add(i[3], ~@as(u64, 0))) |remaining| {
        const index = add(i[2], unit) orelse return null;
        if (index == remaining or !pointer(cmp, index)) return null;
        var scan = Scan{ .index = index, .unit = unit, .remaining = remaining };
        if (cmp.src == .reg) {
            const needle = cmp.src.reg;
            if (index == needle or remaining == needle or !low(cmp, cmp.src, needle)) return null;
            scan.needle = needle;
        } else if (cmp.src != .imm or cmp.src.imm != 0) return null;
        return scan;
    }
    const index = add(i[2], 1) orelse return null;
    const stop = i[3];
    if (stop.kind != .cmp or stop.size != 64 or stop.dst != .reg or !low(stop, stop.src, index) or
        stop.dst.reg == index or cmp.src != .imm or cmp.src.imm != 0 or unit != 2 or !plain(cmp)) return null;
    const mem = cmp.raw;
    if (!mem.has_sib or mem.sib >> 6 != 1 or (mem.mod() == 0 and mem.sib & 7 == 5)) return null;
    const base: u4 = (mem.rexB() << 3) | @as(u4, @truncate(mem.sib & 7));
    const scaled: u4 = (mem.rexX() << 3) | @as(u4, @truncate((mem.sib >> 3) & 7));
    if (scaled == 4 or scaled != index or base == index) return null;
    return .{ .index = index, .unit = unit, .base = base, .limit = stop.dst.reg };
}

// movsx/movzx tmp,[ptr]; cmp tmp,needle; je found / cmove result,ptr
// add ptr,unit; test tmp,tmp; jne back
// Skip only nonzero lanes whose low bits cannot equal the needle. A
// wider compare can produce a false hit, which the scalar loop resolves.
// The last-match form must leave its saved pointer untouched on a miss.
fn search(b: *const ir.Block, insns: []const ?Insn) ?Scan {
    const i = sequence(6, insns, b.start) orelse return null;
    const load = i[0];
    if ((load.kind != .movsx and load.kind != .movzx) or load.size != 32 or load.src != .address or
        (load.source_size != 8 and load.source_size != 16)) return null;
    const unit = load.source_size / 8;
    const index = add(i[3], unit) orelse return null;
    const tmp = load.dst.reg;
    if (tmp == index or !pointer(load, index)) return null;
    const cmp = i[1];
    if (cmp.kind != .cmp or cmp.size < load.source_size or cmp.dst != .reg or cmp.src != .reg) return null;
    const needle = if (low(cmp, cmp.dst, tmp)) cmp.src else if (low(cmp, cmp.src, tmp)) cmp.dst else return null;
    if (!low(cmp, needle, needle.reg) or needle.reg == tmp or needle.reg == index) return null;
    const found = i[2];
    if (b.count == 3) {
        if (!branch(found, 4)) return null;
    } else {
        if (found.kind != .cmov or found.size != 64 or found.raw.op & 15 != 4 or !low(found, found.src, index)) return null;
        const saved = found.dst.reg;
        if (saved == needle.reg or saved == index or saved == tmp) return null;
    }
    const test_reg = i[4];
    if (test_reg.kind != .test_ or test_reg.size < load.source_size or !low(test_reg, test_reg.dst, tmp) or
        !low(test_reg, test_reg.src, tmp) or !branch(i[5], 5) or i[5].target != b.start) return null;
    return .{ .index = index, .needle = needle.reg, .unit = unit };
}

// cmp tmp,[right] / jne out
// add right,unit / movzx tmp,[left] / add left,unit / test tmp,tmp / jne back
// Advance at the ADD after a successful comparison. The first element
// being compared at the loop head may have come from a register.
fn strings(b: *const ir.Block, insns: []const ?Insn) ?Scan {
    const i = sequence(7, insns, b.taken) orelse return null;
    if (b.taken + i[0].raw.len + i[1].raw.len != b.start or !branch(i[1], 5) or !branch(i[6], 5)) return null;
    const load = i[3];
    if (load.kind != .movzx or load.size != 32 or load.src != .address) return null;
    const unit = load.source_size / 8;
    const left = add(i[4], unit) orelse return null;
    const right = add(i[2], unit) orelse return null;
    const tmp = load.dst.reg;
    if (left == right or tmp == left or tmp == right or !pointer(load, left)) return null;
    const cmp = i[0];
    const test_reg = i[5];
    if (cmp.kind != .cmp or cmp.size != load.source_size or !low(cmp, cmp.dst, tmp) or
        cmp.src != .address or !pointer(cmp, right) or test_reg.kind != .test_ or
        test_reg.size != cmp.size or !low(test_reg, test_reg.dst, tmp) or !low(test_reg, test_reg.src, tmp)) return null;
    return .{ .index = left, .right = right, .unit = unit };
}

// movzx tmp,[a+index] / cmp [b+index],tmp / jb out / ja out
// add index,1 / cmp limit,index / jne back
fn bounded(b: *const ir.Block, insns: []const ?Insn) ?Scan {
    const i = sequence(7, insns, b.start) orelse return null;
    if (!branch(i[2], 2) or !branch(i[3], 7) or !branch(i[6], 5) or i[6].target != b.start) return null;
    const index = add(i[4], 1) orelse return null;
    const stop = i[5];
    if (stop.kind != .cmp or stop.size != 64 or stop.dst != .reg or !low(stop, stop.src, index)) return null;
    const limit = stop.dst.reg;
    const load = i[0];
    const cmp = i[1];
    if (load.kind != .movzx or load.size != 32 or load.source_size != 8 or load.src != .address or
        cmp.kind != .cmp or cmp.size != 8 or cmp.dst != .address or !low(cmp, cmp.src, load.dst.reg) or
        !plain(load) or !plain(cmp)) return null;
    const a = sibBase(load, index) orelse return null;
    const right = sibBase(cmp, index) orelse return null;
    const tmp = load.dst.reg;
    if (index == limit or tmp == index or tmp == a or tmp == right or tmp == limit) return null;
    return .{ .index = index, .base = a, .right = right, .limit = limit, .unit = 1 };
}
