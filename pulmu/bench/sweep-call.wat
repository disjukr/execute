;; SPDX-License-Identifier: MIT
;; One traversal from either incoming branch through the next result
;; test. The entry PC already selects the initial step. Other incoming
;; edges may leave any dead value in EAX. Skip the first TEST and JNZ and
;; executes them at the end, keeping the same number of instructions.
(func (export "f") (param i64 i64 i64 i64 i64) (result i64)
  (local $done i64) (local $miss i64)
  (i64.store (i64.const 0) (i64.extend_i32_u
    (i32.ne (i32.wrap_i64 (global.get $firstPC)) (i32.add (global.get $head) (i32.const 4)))))
  (local.set $done (call $sweep (i64.const 0) (i64.const 0) (i64.const 0)
      (i64.const 0) (i64.const 1)))
  (local.set $miss (i64.extend_i32_u (i32.eqz (i32.load (i64.const 0)))))
  ;; The vector result is a boolean, so PF and ZF both equal miss.
  (i64.store (i64.const 136) (i64.const 0))
  (i64.store (i64.const 144) (local.get $miss))
  (i64.store (i64.const 152) (i64.const 0))
  (i64.store (i64.const 160) (local.get $miss))
  (i64.store (i64.const 168) (i64.const 0))
  (i64.store (i64.const 176) (i64.const 0))
  (i64.store (i64.const 128) (i64.extend_i32_u
    (i32.add (global.get $head)
      (select (i32.const 4) (i32.const -53) (i32.wrap_i64 (local.get $miss))))))
  (local.get $done))
