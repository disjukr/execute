;; SPDX-License-Identifier: MIT
;; The process owns a zero-filled, non-guest range for decoded blocks.
;; The first word of each set guards only its bytes. No callback or
;; allocation occurs while copying. A busy set is never waited on.
(module
  (import "adapter" "memory" (memory $guest i64 0 262144 shared))
  (import "engine" "state" (memory $state 1))
  (global $control (mut i64) (i64.const 0))

  (func (export "useDecodeCache") (param $address i64)
    (global.set $control (local.get $address)))
  (func (export "decodeSet") (param $pc i64) (result i64)
    (local $word i64) (local $hash i32)
    (if (i64.eqz (global.get $control)) (then (return (i64.const 0))))
    (local.set $word (i64.atomic.load (global.get $control)))
    (if (i64.eqz (local.get $word)) (then (return (i64.const 0))))
    (local.set $hash (i32.mul (i32.wrap_i64
        (i64.xor (local.get $pc) (i64.shr_u (local.get $pc) (i64.const 32)))) (i32.const 0x9e3779b1)))
    (local.set $hash (i32.xor (local.get $hash) (i32.shr_u (local.get $hash) (i32.const 16))))
    (i64.add
      (i64.and (local.get $word) (i64.const -4096))
      (i64.mul (i64.const 12288)
        (i64.and (i64.extend_i32_u (local.get $hash))
          (i64.and (local.get $word) (i64.const 4095))))))

  (func (export "enterDecode") (param $set i64) (result i32)
    (i32.eqz (i32.atomic.rmw.cmpxchg (local.get $set) (i32.const 0) (i32.const 1))))
  (func (export "leaveDecode") (param $set i64)
    (i32.atomic.store (local.get $set) (i32.const 0)))

  ;; Compare the CPU's own validated snapshot including any instruction
  ;; tail on a second page. Neither side can read past the actual length.
  (func (export "matchDecode") (param $a i64) (param $b i32) (param $n i32) (result i32)
    (if (i32.ge_u (local.get $n) (i32.const 16)) (then
      (loop $next
        (if (v128.any_true (v128.xor (v128.load $guest align=1 (local.get $a))
                                     (v128.load $state align=1 (local.get $b))))
          (then (return (i32.const 0))))
        (if (i32.eq (local.get $n) (i32.const 16)) (then (return (i32.const 1))))
        (if (i32.lt_u (local.get $n) (i32.const 32)) (then
          (local.set $n (i32.sub (local.get $n) (i32.const 16)))
          (local.set $a (i64.add (local.get $a) (i64.extend_i32_u (local.get $n))))
          (local.set $b (i32.add (local.get $b) (local.get $n)))
          (local.set $n (i32.const 16))
          (br $next)))
        (local.set $a (i64.add (local.get $a) (i64.const 16)))
        (local.set $b (i32.add (local.get $b) (i32.const 16)))
        (local.set $n (i32.sub (local.get $n) (i32.const 16)))
        (br $next))))
    (if (i32.and (local.get $n) (i32.const 8)) (then
      (if (i64.ne
            (i64.load $guest align=1 (local.get $a))
            (i64.load $state align=1 (local.get $b)))
        (then (return (i32.const 0))))
      (local.set $a (i64.add (local.get $a) (i64.const 8)))
      (local.set $b (i32.add (local.get $b) (i32.const 8)))))
    (if (i32.and (local.get $n) (i32.const 4)) (then
      (if (i32.ne
            (i32.load $guest align=1 (local.get $a))
            (i32.load $state align=1 (local.get $b)))
        (then (return (i32.const 0))))
      (local.set $a (i64.add (local.get $a) (i64.const 4)))
      (local.set $b (i32.add (local.get $b) (i32.const 4)))))
    (if (i32.and (local.get $n) (i32.const 2)) (then
      (if (i32.ne
            (i32.load16_u $guest align=1 (local.get $a))
            (i32.load16_u $state align=1 (local.get $b)))
        (then (return (i32.const 0))))
      (local.set $a (i64.add (local.get $a) (i64.const 2)))
      (local.set $b (i32.add (local.get $b) (i32.const 2)))))
    (if (i32.and (local.get $n) (i32.const 1)) (then
      (if (i32.ne
            (i32.load8_u $guest align=1 (local.get $a))
            (i32.load8_u $state align=1 (local.get $b)))
        (then (return (i32.const 0))))))
    (i32.const 1))

  ;; Binaryen cannot yet merge memory.copy across 32- and 64-bit
  ;; memories. Copy whole vectors and an exact tail in each direction.
  (func (export "copyDecode") (param $dst i32) (param $src i64) (param $n i32)
    ;; Private payloads always contain a whole number of u64 words.
    (if (i32.ge_u (local.get $n) (i32.const 16)) (then
      (loop $next
        (v128.store $state align=1 (local.get $dst) (v128.load $guest align=1 (local.get $src)))
        (local.set $src (i64.add (local.get $src) (i64.const 16)))
        (local.set $dst (i32.add (local.get $dst) (i32.const 16)))
        (local.set $n (i32.sub (local.get $n) (i32.const 16)))
        (br_if $next (i32.ge_u (local.get $n) (i32.const 16))))))
    (if (local.get $n) (then
      (i64.store $state align=1 (local.get $dst) (i64.load $guest align=1 (local.get $src))))))

  (func (export "putDecode") (param $dst i64) (param $src i32) (param $n i32)
    (if (i32.ge_u (local.get $n) (i32.const 16)) (then
      (loop $next
        (v128.store $guest align=1 (local.get $dst) (v128.load $state align=1 (local.get $src)))
        (local.set $src (i32.add (local.get $src) (i32.const 16)))
        (local.set $dst (i64.add (local.get $dst) (i64.const 16)))
        (local.set $n (i32.sub (local.get $n) (i32.const 16)))
        (br_if $next (i32.ge_u (local.get $n) (i32.const 16))))))
    ;; In addition to operand words this copies the original code bytes.
    (if (i32.and (local.get $n) (i32.const 8)) (then
      (i64.store $guest align=1 (local.get $dst) (i64.load $state align=1 (local.get $src)))
      (local.set $src (i32.add (local.get $src) (i32.const 8)))
      (local.set $dst (i64.add (local.get $dst) (i64.const 8)))))
    (if (i32.and (local.get $n) (i32.const 4)) (then
      (i32.store $guest align=1 (local.get $dst) (i32.load $state align=1 (local.get $src)))
      (local.set $src (i32.add (local.get $src) (i32.const 4)))
      (local.set $dst (i64.add (local.get $dst) (i64.const 4)))))
    (if (i32.and (local.get $n) (i32.const 2)) (then
      (i32.store16 $guest align=1 (local.get $dst) (i32.load16_u $state align=1 (local.get $src)))
      (local.set $src (i32.add (local.get $src) (i32.const 2)))
      (local.set $dst (i64.add (local.get $dst) (i64.const 2)))))
    (if (i32.and (local.get $n) (i32.const 1)) (then
      (i32.store8 $guest (local.get $dst) (i32.load8_u $state (local.get $src)))))))
