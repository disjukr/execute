;; SPDX-License-Identifier: MIT
;; Start at either incoming branch or at the call block itself.
;; An incoming branch already selects the first step. The call block
;; has no preceding traversal, so charge the two consumer instructions.
(func (export "f") (param i64 i64 i64 i64 i64) (result i64)
  (local $done i64) (local $miss i64)
  (; sweep incoming ;)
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
  (; sweep result ;))
