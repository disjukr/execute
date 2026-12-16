;; SPDX-License-Identifier: GPL-2.0-or-later
;; Use a JS observer as a funcref for a separate validation run only.
(module
  (import "env" "observe" (func $observe (param i64 i64 i64 i64) (result i64)))
  (export "f" (func $observe)))
