// SPDX-License-Identifier: GPL-2.0-or-later
//! Normalize kwemu's decoded instructions. A failed decode, missing byte,
//! unsupported prefix or unsupported operand ends this path before the
//! instruction. No disassembly of jump tables or unreachable padding.
const std = @import("std");
const d = @import("kw").decode;

const Reader = struct {
    bytes: []const u8,

    pub fn peek(self: *Reader) d.DecodeError!u8 {
        if (self.bytes.len == 0) return error.CrossPage;
        return self.bytes[0];
    }

    pub fn next(self: *Reader) d.DecodeError!u8 {
        const v = try self.peek();
        self.bytes = self.bytes[1..];
        return v;
    }
};

pub const Kind = enum {
    nop,
    mov,
    movzx,
    movsx,
    lea,
    xchg,
    bswap,
    xadd,
    cmpxchg,
    cmov,
    set,
    add,
    or_,
    adc,
    sbb,
    and_,
    sub,
    xor,
    cmp,
    test_,
    inc,
    dec,
    neg,
    not_,
    shift,
    imul,
    wide_mul,
    wide_imul,
    sign_high,
    xmm_move,
    xmm_scalar,
    xmm_from_gpr,
    xmm_to_gpr,
    xmm_mask,
    xmm_and,
    xmm_andn,
    xmm_or,
    xmm_xor,
    jump,
    branch,
    call,
    indirect,
    push,
    push_flags,
    read_control,
    pop,
    ret,
};

pub const Operand = union(enum) {
    reg: u4,
    imm: u64,
    address,
};

pub const Insn = struct {
    raw: d.Insn,
    kind: Kind,
    size: u8,
    source_size: u8,
    dst: Operand = .{ .reg = 0 },
    src: Operand = .{ .reg = 0 },
    target: u64 = 0,
    external: bool = false,
    factor: ?u64 = null,

    pub fn isBranch(self: Insn) bool {
        return self.kind == .branch or self.kind == .jump;
    }

    pub fn endsPath(self: Insn) bool {
        return self.kind == .ret or self.kind == .call or self.kind == .indirect;
    }
};

fn sign(comptime T: type, v: u64) u64 {
    const U = std.meta.Int(.unsigned, @bitSizeOf(T));
    return @bitCast(@as(i64, @as(T, @bitCast(@as(U, @truncate(v))))));
}

const alu = [_]Kind{ .add, .or_, .adc, .sbb, .and_, .sub, .xor, .cmp };

fn binary(i: d.Insn, kind: Kind, size: u8, dst: Operand, src: Operand) Insn {
    return .{ .raw = i, .kind = kind, .size = size, .source_size = size, .dst = dst, .src = src };
}

fn vector(i: d.Insn, reg: Operand, rm: Operand) ?Insn {
    // No VEX or MMX forms. Legacy XMM writes preserve YMM[255:128].
    if ((i.p_f2 and i.p_f3) or (i.p_66 and (i.p_f2 or i.p_f3))) return null;
    const scalar = i.p_f2 or i.p_f3;
    const size: u8 = if (i.rexW()) 64 else 32;
    switch (i.op) {
        0x50, 0xd7 => {
            if (scalar or !i.isReg() or (i.op == 0xd7 and !i.p_66)) return null;
            const lane: u8 = if (i.op == 0xd7) 8 else if (i.p_66) 64 else 32;
            return binary(i, .xmm_mask, lane, reg, rm);
        },
        0x10, 0x11 => {
            const kind: Kind = if (scalar) .xmm_scalar else .xmm_move;
            const width: u8 = if (i.p_f3) 32 else if (i.p_f2) 64 else 128;
            return if (i.op == 0x10) binary(i, kind, width, reg, rm) else binary(i, kind, width, rm, reg);
        },
        0x28, 0x29 => {
            if (scalar) return null;
            return if (i.op == 0x28) binary(i, .xmm_move, 128, reg, rm) else binary(i, .xmm_move, 128, rm, reg);
        },
        0x6f, 0x7f => {
            if (!i.p_66 and !i.p_f3) return null;
            return if (i.op == 0x6f) binary(i, .xmm_move, 128, reg, rm) else binary(i, .xmm_move, 128, rm, reg);
        },
        0x6e => return if (i.p_66) binary(i, .xmm_from_gpr, size, reg, rm) else null,
        0x7e => {
            if (i.p_f3) return binary(i, .xmm_move, 64, reg, rm);
            return if (i.p_66) binary(i, .xmm_to_gpr, size, rm, reg) else null;
        },
        0xd6 => return if (i.p_66) binary(i, .xmm_move, 64, rm, reg) else null,
        0x54...0x57, 0xdb, 0xdf, 0xeb, 0xef => {
            if (scalar or (i.op >= 0xdb and !i.p_66)) return null;
            return binary(i, switch (i.op) {
                0x54, 0xdb => .xmm_and,
                0x55, 0xdf => .xmm_andn,
                0x56, 0xeb => .xmm_or,
                else => .xmm_xor,
            }, 128, reg, rm);
        },
        else => return null,
    }
}

pub fn at(bytes: []const u8, offset: u32) ?Insn {
    var reader = Reader{ .bytes = bytes[offset..] };
    const i = d.decode(&reader, false) catch return null;
    if (i.is_vex or !d.validEncoding(i)) return null;
    const op = i.op;
    const mod: u3 = @truncate(i.modrm >> 3);
    const reg = Operand{ .reg = i.regField() };
    const rm: Operand = if (i.isReg()) .{ .reg = i.rmField() } else .address;
    if (i.map == .of) {
        if (vector(i, reg, rm)) |v| return v;
    }
    if (i.p_f2 or i.p_f3) return null;
    const acc = Operand{ .reg = 0 };
    const r = Operand{ .reg = i.opReg() };
    const width = i.op_size;
    const w = if (op & 1 == 0) 8 else width;
    const imm = Operand{ .imm = if (width == 64) sign(i32, i.imm) else i.imm };

    // Only explicitly supported read-modify-write forms may reach the
    // locked lowering. validEncoding already rejects register destinations.
    if (i.p_lock) {
        if (i.map == .of) return switch (op) {
            0xb0, 0xb1 => binary(i, .cmpxchg, w, rm, reg),
            0xc0, 0xc1 => binary(i, .xadd, w, rm, reg),
            else => null,
        };
        if (i.map != .one) return null;
        switch (op) {
            0x00, 0x01, 0x08, 0x09, 0x10, 0x11, 0x18, 0x19, 0x20, 0x21, 0x28, 0x29, 0x30, 0x31, 0x80, 0x81, 0x83, 0x86, 0x87, 0xfe, 0xff => {},
            0xf6, 0xf7 => if (mod != 2) return null,
            else => return null,
        }
    }

    const short = i.map == .one and (op == 0xeb or (op >= 0x70 and op <= 0x7f));
    if (i.map == .one and op == 0xe8)
        return binary(i, .call, 64, acc, .{ .imm = @as(u64, offset) +% i.len +% sign(i32, i.imm) });
    if (short or (i.map == .one and op == 0xe9) or (i.map == .of and op >= 0x80 and op <= 0x8f)) {
        const rel = if (short) sign(i8, i.imm) else sign(i32, i.imm);
        const target = @as(u64, offset) +% i.len +% rel;
        return .{
            .kind = if (op == 0xe9 or op == 0xeb) .jump else .branch,
            .raw = i,
            .size = width,
            .source_size = width,
            .target = target,
            .external = target >= bytes.len,
        };
    }
    if (i.map == .of and op == 0x1f and mod == 0) return binary(i, .nop, width, acc, acc);
    if (i.map == .one and op == 0x8d and !i.isReg()) return binary(i, .lea, width, reg, rm);

    if (i.map == .of) {
        switch (op) {
            // Match kwemu's nonfaulting prefetch hints. Do not materialize
            // the effective address or touch the guest's data TLB.
            0x0d, 0x18 => return if (i.isReg()) null else binary(i, .nop, width, acc, acc),
            0x40...0x4f => return binary(i, .cmov, width, reg, rm),
            0x90...0x9f => return binary(i, .set, 8, rm, acc),
            0xae => return if (mod == 3 and !i.isReg() and !i.p_66) binary(i, .read_control, 32, rm, acc) else null,
            0xaf => return binary(i, .imul, width, reg, rm),
            0xc8...0xcf => return if (width == 16) null else binary(i, .bswap, width, r, r),
            0xb6, 0xb7, 0xbe, 0xbf => {
                var insn = binary(i, if (op & 8 != 0) .movsx else .movzx, width, reg, rm);
                insn.source_size = if (op & 1 == 0) 8 else 16;
                return insn;
            },
            else => return null,
        }
    }
    if (i.map != .one) return null;
    if (op < 0x40 and op & 7 < 6) {
        const kind = alu[op >> 3];
        return if (op & 4 != 0)
            binary(i, kind, w, acc, imm)
        else if (op & 2 != 0)
            binary(i, kind, w, reg, rm)
        else
            binary(i, kind, w, rm, reg);
    }
    switch (op) {
        0x50...0x57 => return binary(i, .push, width, acc, r),
        0x58...0x5f => return binary(i, .pop, width, r, acc),
        0x63 => {
            if (width != 64) return null;
            var insn = binary(i, .movsx, 64, reg, rm);
            insn.source_size = 32;
            return insn;
        },
        0x68, 0x6a => return binary(i, .push, width, acc, if (op == 0x6a) .{ .imm = sign(i8, i.imm) } else imm),
        0x69, 0x6b => {
            var insn = binary(i, .imul, width, reg, rm);
            insn.factor = if (op == 0x6b) sign(i8, i.imm) else imm.imm;
            return insn;
        },
        0x80, 0x81, 0x83 => return binary(i, alu[mod], w, rm, if (op == 0x83) .{ .imm = sign(i8, i.imm) } else imm),
        0x84, 0x85 => return binary(i, .test_, w, rm, reg),
        0x86, 0x87 => return binary(i, .xchg, w, rm, reg),
        0x88, 0x89 => return binary(i, .mov, w, rm, reg),
        0x8a, 0x8b => return binary(i, .mov, w, reg, rm),
        0x8c => return if (mod < 6) binary(i, .read_control, if (i.isReg()) width else 16, rm, acc) else null,
        0x8f => return if (mod == 0) binary(i, .pop, if (i.p_66 and !i.rexW()) 16 else 64, rm, acc) else null,
        0x90...0x97 => return binary(i, if (i.opReg() == 0) .nop else .xchg, width, acc, r),
        0x98 => {
            var insn = binary(i, .movsx, width, acc, acc);
            insn.source_size = width / 2;
            return insn;
        },
        0x99 => return binary(i, .sign_high, width, .{ .reg = 2 }, acc),
        0x9c => return binary(i, .push_flags, width, acc, acc),
        0xa8, 0xa9 => return binary(i, .test_, w, acc, imm),
        0xb0...0xbf => return binary(i, .mov, if (op < 0xb8) 8 else width, r, .{ .imm = i.imm }),
        0xc0, 0xc1, 0xd0...0xd3 => {
            var insn = binary(i, .shift, w, rm, switch (op) {
                0xc0, 0xc1 => .{ .imm = i.imm },
                0xd0, 0xd1 => .{ .imm = 1 },
                else => .{ .reg = 1 },
            });
            insn.source_size = 8;
            return insn;
        },
        0xc2, 0xc3 => return binary(i, .ret, width, acc, acc),
        0xc6, 0xc7 => return if (mod == 0) binary(i, .mov, w, rm, imm) else null,
        0xf6, 0xf7 => return switch (mod) {
            0 => binary(i, .test_, w, rm, imm),
            2, 3 => binary(i, if (mod == 2) .not_ else .neg, w, rm, acc),
            4, 5 => binary(i, if (mod == 4) .wide_mul else .wide_imul, w, acc, rm),
            else => null,
        },
        0xfe, 0xff => {
            if (mod < 2) return binary(i, if (mod == 0) .inc else .dec, w, rm, acc);
            if (op == 0xfe) return null;
            return switch (mod) {
                2, 4 => binary(i, if (mod == 2) .call else .indirect, 64, acc, rm),
                6 => binary(i, .push, if (i.p_66 and !i.rexW()) 16 else 64, acc, rm),
                else => null,
            };
        },
        else => return null,
    }
}
