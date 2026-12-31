;; SPDX-License-Identifier: MIT
;; Only installation crosses the host function-reference boundary. Every
;; invocation in the execution loop uses one checked Wasm function type.
(module
  (import "engine" "registerPage" (func $page (param i64 i64 i32 i32) (result i32)))
  (import "engine" "registerEntry" (func $entry
    (param i64 i64 i64 i64 i64 i32 i32 i32 i32 i32) (result i32)))
  (table $targets (export "targets") 1 funcref)

  (func $publish (param $index i32) (param $body funcref)
    (if (i32.eqz (local.get $index)) (then return))
    (if (i32.ge_u (local.get $index) (table.size $targets))
      (then
        (if (i32.eq (table.grow $targets (ref.null func) (i32.const 256)) (i32.const -1))
          (then unreachable))))
    (table.set $targets (local.get $index) (local.get $body)))

  (func (export "releaseSlot") (param $index i32)
    (table.set $targets (local.get $index) (ref.null func)))
  (func (export "resetTable")
    (table.fill $targets (i32.const 0) (ref.null func) (table.size $targets)))

  (func (export "linkPage") (param $base i64) (param $epoch i64) (param $body funcref)
      (param $dense i32) (param $deps i32) (result i32)
    (local $index i32)
    (call $publish (local.tee $index
      (call $page (local.get $base) (local.get $epoch) (local.get $dense) (local.get $deps)))
      (local.get $body))
    (i32.ne (local.get $index) (i32.const 0)))

  (func (export "markJit") (param $base i64) (param $pc i64) (param $body funcref)
      (param $budget i64) (param $tier i32) (param $dense i32) (param $observe i32) (param $label i32) (param $polls i32)
    (call $publish (call $entry (local.get $base) (local.get $pc) (local.get $base)
      (i64.extend_i32_u (local.get $label)) (local.get $budget) (local.get $tier)
      (local.get $dense) (local.get $observe) (i32.const 0) (local.get $polls)) (local.get $body)))

  (func (export "markRegion") (param $base i64) (param $pc i64) (param $body funcref)
      (param $origin i64) (param $label i32) (param $polls i32)
    (call $publish (call $entry (local.get $base) (local.get $pc) (local.get $origin)
      (i64.extend_i32_u (local.get $label)) (i64.const 0) (i32.const 2)
      (i32.const 0) (i32.const 0) (i32.const 0) (local.get $polls)) (local.get $body)))

  (func (export "markJoined") (param $base i64) (param $pc i64) (param $body funcref)
      (param $origin i64) (param $label i32) (param $polls i32) (param $review i32)
    (call $publish (call $entry (local.get $base) (local.get $pc) (local.get $origin)
      (i64.extend_i32_u (local.get $label)) (i64.extend_i32_u (local.get $review)) (i32.const 1)
      (i32.const 0) (i32.const 1) (i32.const 1) (local.get $polls)) (local.get $body)))

  (func (export "markBound") (param $base i64) (param $pc i64) (param $body funcref)
      (param $origin i64) (param $arg i64) (param $budget i64)
    (call $publish (call $entry (local.get $base) (local.get $pc) (local.get $origin)
      (local.get $arg) (local.get $budget) (i32.const 1)
      (i32.const 0) (i32.const 0) (i32.const 0) (i32.const 0)) (local.get $body))))
