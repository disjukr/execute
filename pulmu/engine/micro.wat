;; SPDX-License-Identifier: MIT
;; The build-time generator supplies the branch table and every handler.
;; The program and its temporaries are private to this CPU. Architectural
;; values are read and committed in the shared frame only.
(module
  (import "adapter" "memory" (memory $guest i64 0 262144 shared))
  (import "engine" "state" (memory $state 1))
  (import "memory" "operandCheck" (func $check (param i64 i64 i32 i32 i32) (result i32)))
  (import "memory" "operandRead" (func $read (param i64 i32 i32 i32 i32) (result i64)))
  (import "memory" "operandWrite" (func $write (param i64 i32 i32 i32 i32 i64)))
  (import "memory" "operandRelease" (func $release))
  (import "engine" "assist" (func $assist (param i32 i64 i64 i64 i64 i64 i64) (result i64)))
  (import "engine" "fp" (func $fp (param i32 i64 i64 i64 i64 i64) (result i64)))
  (import "engine" "fpMeta" (func $meta (result i64)))
  (import "engine" "microFloat4" (func $float4 (param i32 i64 i64 i64 i64 i64) (result i64)))
  (import "engine" "microLow" (func $low (result i64)))
  (import "engine" "microHigh" (func $high (result i64)))
  (import "engine" "microPair" (func $pair (param i32 i32 i32 i64 i64) (result i64)))
  (import "engine" "microTriple" (func $triple (param i32 i64 i64 i64 i64) (result i64)))
  (import "engine" "microShuffle" (func $shuffle (param i64 i64 i64 i64 i64) (result i64)))
  ;; @generated
)
