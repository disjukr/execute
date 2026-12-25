;; SPDX-License-Identifier: MIT
;; Private byte cursor for the engine specialization of x86.match_opcode.
;; All instructions read a published byte window, never the live guest.
(module
  (import "engine" "state" (memory 1))
  (global $base (mut i32) (i32.const 0))
  (global $limit (mut i32) (i32.const 0))
  (global $pos (mut i32) (i32.const 0))
  (global $error (mut i32) (i32.const 0))
  (func (export "position") (result i32) (global.get $pos))

  ;; The first absent byte determines the error. On byte 16 the length
  ;; check precedes the fetch even when the window is exactly 15 bytes.
  (func $byte (export "byte") (result i32)
    (local $p i32)
    (if (i32.ge_u (local.tee $p (global.get $pos)) (global.get $limit))
      (then (global.set $pos (global.get $error)) (return (global.get $error))))
    (global.set $pos (i32.add (local.get $p) (i32.const 1)))
    (i32.load8_u (i32.add (global.get $base) (local.get $p))))

  (func $imm (export "immediate") (param $n i32) (result i64)
    (local $p i32) (local $end i32)
    (local.set $end (i32.add (local.tee $p (global.get $pos)) (local.get $n)))
    (if (i32.gt_u (local.get $end) (global.get $limit))
      (then (global.set $pos (global.get $error)) (return (i64.const 0))))
    (global.set $pos (local.get $end))
    (local.set $p (i32.add (global.get $base) (local.get $p)))
    (if (i32.eq (local.get $n) (i32.const 4))
      (then (return (i64.load32_u align=1 (local.get $p)))))
    (if (i32.eq (local.get $n) (i32.const 1))
      (then (return (i64.load8_u (local.get $p)))))
    (if (i32.eq (local.get $n) (i32.const 2))
      (then (return (i64.load16_u align=1 (local.get $p)))))
    (i64.load align=1 (local.get $p)))

  ;; opcode | operand override:8 | address override:9 | LOCK:10 |
  ;; REX:11..17 | REP:18..25 | segment:26..28
  (func (export "start") (param $ptr i32) (param $size i32) (param $wide i32) (result i32)
    (local $b i32) (local $flags i32) (local $rex i32) (local $rep i32) (local $seg i32)
    (global.set $base (local.get $ptr))
    (global.set $pos (i32.const 0))
    (global.set $limit (select (local.get $size) (i32.const 15)
      (i32.lt_u (local.get $size) (i32.const 15))))
    (global.set $error (select (i32.const -2) (i32.const -3)
      (i32.lt_u (local.get $size) (i32.const 15))))
    (loop $prefix
      (if (i32.lt_s (local.tee $b (call $byte)) (i32.const 0))
        (then (return (local.get $b))))
      (if (i32.and (local.get $wide)
            (i32.eq (i32.and (local.get $b) (i32.const 0xf0)) (i32.const 0x40)))
        (then (local.set $rex (local.get $b)) (br $prefix)))
      (block $legacy
        (if (i32.eq (i32.and (local.get $b) (i32.const 0xfe)) (i32.const 0x66))
          (then
            (local.set $flags (i32.or (local.get $flags)
              (i32.shl (i32.const 256) (i32.and (local.get $b) (i32.const 1)))))
            (br $legacy)))
        (if (i32.eq (local.get $b) (i32.const 0xf0))
          (then (local.set $flags (i32.or (local.get $flags) (i32.const 1024)))
            (br $legacy)))
        (if (i32.eq (i32.and (local.get $b) (i32.const 0xfe)) (i32.const 0xf2))
          (then (local.set $rep (local.get $b)) (br $legacy)))
        (if (i32.eq (i32.and (local.get $b) (i32.const 0xfe)) (i32.const 0x64))
          (then (local.set $seg (i32.sub (local.get $b) (i32.const 0x5f))) (br $legacy)))
        (if (i32.eq (i32.and (local.get $b) (i32.const 0xe7)) (i32.const 0x26))
          (then (local.set $seg (select (i32.const 0)
            (i32.shr_u (i32.sub (local.get $b) (i32.const 0x1e)) (i32.const 3))
            (local.get $wide))) (br $legacy)))
        (return (i32.or (i32.or (local.get $b) (local.get $flags))
          (i32.or (i32.shl (local.get $rex) (i32.const 11))
            (i32.or (i32.shl (local.get $rep) (i32.const 18))
                    (i32.shl (local.get $seg) (i32.const 26)))))))
      ;; Any following legacy prefix cancels a preceding REX.
      (local.set $rex (i32.const 0))
      (br $prefix))
    unreachable)

  ;; The two register fields use zero for absent and register + 1
  ;; otherwise. RIP is 17. The upper word is the signed displacement.
  (func (export "address") (param $modrm i32) (param $bits i32)
      (param $rex i32) (param $wide i32) (result i64)
    (local $mode i32) (local $base i32) (local $index i32) (local $scale i32)
    (local $sib i32) (local $s i32) (local $disp i32) (local $short i32)
    (local.set $mode (i32.shr_u (local.get $modrm) (i32.const 6)))
    (local.set $base (i32.and (local.get $modrm) (i32.const 7)))
    (if (local.tee $short (i32.eq (local.get $bits) (i32.const 16)))
      (then
        ;; BX+SI, BX+DI, BP+SI, BP+DI, SI, DI, disp16/BP, BX
        (if (i32.lt_u (local.get $base) (i32.const 4))
          (then (local.set $index (i32.add (i32.const 7) (i32.and (local.get $base) (i32.const 1))))))
        (if (i32.and (i32.eqz (local.get $mode)) (i32.eq (local.get $base) (i32.const 6)))
          (then
            (local.set $base (i32.const 0))
            (local.set $disp (i32.extend16_s (i32.wrap_i64 (call $imm (i32.const 2))))))
          (else
            (local.set $base (i32.and (i32.const 15)
              (i32.shr_u (i32.const 0x46876644) (i32.shl (local.get $base) (i32.const 2))))))))
      (else
        (if (local.tee $sib (i32.eq (local.get $base) (i32.const 4)))
          (then
            (if (i32.lt_s (local.tee $s (call $byte)) (i32.const 0))
              (then (return (i64.const 0))))
            (local.set $scale (i32.shr_u (local.get $s) (i32.const 6)))
            (local.set $index (i32.or
              (i32.and (i32.shr_u (local.get $s) (i32.const 3)) (i32.const 7))
              (i32.shl (i32.and (local.get $rex) (i32.const 2)) (i32.const 2))))
            (local.set $index (select (i32.const 0) (i32.add (local.get $index) (i32.const 1))
              (i32.eq (local.get $index) (i32.const 4))))
            (local.set $base (i32.and (local.get $s) (i32.const 7)))))
        (if (i32.and (i32.eqz (local.get $mode)) (i32.eq (local.get $base) (i32.const 5)))
          (then
            (local.set $base (select (i32.const 17) (i32.const 0)
              (i32.and (local.get $wide) (i32.eqz (local.get $sib)))))
            (local.set $disp (i32.wrap_i64 (call $imm (i32.const 4)))))
          (else
            (local.set $base (i32.add (i32.const 1) (i32.or (local.get $base)
              (i32.shl (i32.and (local.get $rex) (i32.const 1)) (i32.const 3)))))))))
    (if (i32.eq (local.get $mode) (i32.const 1))
      (then (local.set $disp (i32.extend8_s (call $byte)))))
    (if (i32.eq (local.get $mode) (i32.const 2))
      (then
        (local.set $disp (i32.wrap_i64
          (call $imm (select (i32.const 2) (i32.const 4) (local.get $short)))))
        (if (local.get $short)
          (then (local.set $disp (i32.extend16_s (local.get $disp)))))))
    (i64.or (i64.shl (i64.extend_i32_u (local.get $disp)) (i64.const 32))
      (i64.extend_i32_u (i32.or (local.get $base)
        (i32.or (i32.shl (local.get $index) (i32.const 8))
                (i32.shl (local.get $scale) (i32.const 16))))))))
