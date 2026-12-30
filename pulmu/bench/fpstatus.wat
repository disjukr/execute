;; SPDX-License-Identifier: MIT
;; One recorded PE32 path raises the masked precision exception by
;; rounding the x87 pi constant to a double on the stack. The inner
;; window starts at PUSH, the outer window includes the mask tests.
(func (export "f") (param i64 i64 i64 i64 i64) (result i64)
  (local $base i32) (local $stack i64) (local $bits i32) (local $zero i32)
  (local.set $base (i32.sub (i32.load (i64.const 32))
    (select (i32.const 44) (i32.const 16) (global.get $outer))))
  (local.set $stack (call $stackRange (i64.extend_i32_u (local.get $base))))
  (if (global.get $outer)
    (then
      (i32.store offset=40 (local.get $stack) (i32.load (i64.const 40)))
      (local.set $bits (i32.and (i32.load offset=48 (local.get $stack)) (i32.const 31)))
      (i32.store offset=20 (local.get $stack) (i32.load (i64.const 24)))
      (i32.store offset=16 (local.get $stack) (i32.load (i64.const 48)))
      (i32.store offset=36 (local.get $stack) (local.get $bits))
      (if (i32.ne (local.get $bits) (i32.const 16)) (then unreachable))
      (if (i32.eqz (i32.and (i32.load8_u offset=56 (local.get $stack)) (i32.const 32)))
        (then unreachable)))
    (else (local.set $bits (i32.load (i64.const 48)))))
  (i32.store offset=12 (local.get $stack) (i32.const 32))
  (i32.store offset=8 (local.get $stack) (global.get $ret))
  ;; The two ECX saves are overwritten by FSTP before either word
  ;; can be observed. With masked exceptions, empty TOP=0 and nearest
  ;; rounding, C1 clears, PE becomes sticky and the old ST(7) keeps
  ;; the full constant, including the bits absent from the store.
  (i64.store (local.get $stack) (i64.const 0x400921fb54442d18))
  (i64.store (i64.const 688) (i64.const 0xc90fdaa22168c235))
  (i64.store (i64.const 696) (i64.const 0x4000))
  (i64.store (i64.const 480) (i64.or
    (i64.and (i64.load (i64.const 480)) (i64.const -513)) (i64.const 32)))
  (i64.store (i64.const 544) (global.get $storePC))
  (i64.store (i64.const 552) (i64.extend_i32_u (local.get $base)))
  (i64.store (i64.const 560) (i64.const 0x51c))
  (local.set $bits (i32.and (local.get $bits) (i32.const -17)))
  (local.set $zero (i32.eqz (local.get $bits)))
  (i64.store (i64.const 0) (i64.extend_i32_u (local.get $zero)))
  (i64.store (i64.const 8) (i64.const 32))
  (i64.store (i64.const 24) (i64.load32_u offset=20 (local.get $stack)))
  (i64.store (i64.const 32) (i64.extend_i32_u (i32.add (local.get $base) (i32.const 48))))
  (i64.store (i64.const 40) (i64.load32_u offset=40 (local.get $stack)))
  (i64.store (i64.const 48) (i64.load32_u offset=16 (local.get $stack)))
  (i64.store (i64.const 128) (i64.load32_u offset=44 (local.get $stack)))
  (i64.store (i64.const 136) (i64.const 0))
  (i64.store (i64.const 144) (i64.extend_i32_u (i32.eqz (i32.and
    (i32.popcnt (i32.and (local.get $bits) (i32.const 255))) (i32.const 1)))))
  (i64.store (i64.const 152) (i64.const 0))
  (i64.store (i64.const 160) (i64.extend_i32_u (local.get $zero)))
  (i64.store (i64.const 168) (i64.extend_i32_u (i32.shr_u (local.get $bits) (i32.const 31))))
  (i64.store (i64.const 176) (i64.const 0))
  (select (i64.const 53) (i64.const 30) (global.get $outer)))
