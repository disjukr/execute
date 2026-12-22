// SPDX-License-Identifier: GPL-2.0-or-later
//! Two SSA values per legacy XMM register. A scalar register move merges
//! with the old destination. The same opcode loading memory clears the
//! other lanes. Neither operation touches the upper half of a YMM register.
const ir = @import("ir.zig");
const x86 = @import("decode.zig");
const Block = ir.Block;
const Ref = ir.Ref;
const Pair = [2]Ref;

fn value(b: *Block, reg: u4) Pair {
    const slot = ir.xmm(reg);
    return .{ b.state[slot], b.state[slot + 1] };
}

fn memory(b: *Block, i: x86.Insn, va: Ref, s: *const ir.Snapshot) !Pair {
    const writing = i.dst == .address;
    const src = if (writing) value(b, i.src.reg) else undefined;
    const raw = i.raw;
    const atomic = raw.op == 0x28 or raw.op == 0x29 or
        (raw.p_66 and (raw.op == 0x6f or raw.op == 0x7f));
    // Validate the entire access before either half of a store.
    if (atomic or (i.size == 128 and i.kind != .xmm_move))
        _ = try b.effect(.{ .op = .check_aligned, .a = va }, s);
    const host = try b.effect(.{ .op = if (writing) .probe_write else .probe_read, .a = va, .imm = i.size / 8 }, s);
    var lanes = Pair{ try b.imm(0), try b.imm(0) };
    if (atomic)
        _ = try b.effect(.{ .op = .begin128, .a = host, .imm = @intFromBool(writing) }, s);
    for (0..if (i.size == 128) @as(usize, 2) else 1) |lane| {
        if (atomic) {
            if (writing) {
                _ = try b.effect(.{ .op = .store_lane, .a = host, .b = src[lane], .imm = 8 * lane }, null);
            } else lanes[lane] = try b.effect(.{ .op = .load_lane, .a = host, .imm = 8 * lane }, null);
        } else {
            const p = if (lane == 0) host else try b.binary(.add, host, try b.imm(8));
            const bytes = @min(i.size / 8, 8);
            if (writing) {
                _ = try b.effect(.{ .op = .store, .a = p, .b = src[lane], .imm = bytes }, null);
            } else lanes[lane] = try b.effect(.{ .op = .load, .a = p, .imm = bytes }, null);
        }
    }
    if (atomic)
        _ = try b.effect(.{ .op = .end128, .imm = @intFromBool(writing) }, if (writing) null else s);
    return lanes;
}

pub fn lift(b: *Block, i: x86.Insn, va: Ref, offset: u64) !void {
    var src: Pair = undefined;
    if (va != ir.none) {
        src = try memory(b, i, va, try b.snapshot(offset));
        if (i.dst == .address) return;
    } else if (i.kind == .xmm_from_gpr) {
        src = .{ b.state[i.src.reg], try b.imm(0) };
    } else {
        src = value(b, i.src.reg);
    }
    if (i.kind == .xmm_to_gpr) {
        b.state[i.dst.reg] = try b.mask(src[0], i.size);
        return;
    }
    if (i.kind == .xmm_mask) {
        const op: ir.Op = switch (i.size) {
            8 => .mask8,
            32 => .mask32,
            64 => .mask64,
            else => unreachable,
        };
        b.state[i.dst.reg] = try b.binary(op, src[0], src[1]);
        return;
    }

    const slot = ir.xmm(i.dst.reg);
    if (i.size < 128) {
        const low = try b.mask(src[0], i.size);
        if (i.kind == .xmm_scalar and i.src == .reg) {
            if (i.size == 32) {
                const upper = try b.binary(.and_, b.state[slot], try b.imm(0xffffffff00000000));
                b.state[slot] = try b.binary(.or_, upper, low);
            } else b.state[slot] = low;
        } else {
            b.state[slot] = low;
            b.state[slot + 1] = try b.imm(0);
        }
        return;
    }
    for (src, 0..) |v, j| {
        const old = b.state[slot + j];
        b.state[slot + j] = switch (i.kind) {
            .xmm_move => v,
            .xmm_and => try b.binary(.and_, old, v),
            .xmm_andn => try b.binary(.and_, try b.binary(.xor, old, try b.imm(~@as(u64, 0))), v),
            .xmm_or => try b.binary(.or_, old, v),
            .xmm_xor => try b.binary(.xor, old, v),
            else => unreachable,
        };
    }
}
