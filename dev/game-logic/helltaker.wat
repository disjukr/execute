;; SPDX-License-Identifier: MIT
;; Assembly-CSharp.dll. Each entry describes one observation point.
;; Inputs for flag fields are canonical booleans. The host owns Unity timing.
(module
  ;; Player.Update, 06000070. After converting the input axes to integers.
  ;; Return action (0 skip, 1 attempt, 2 GameOver(-2)), dx, dy, playerTurn.
  (func (export "input") (param $turn i32) (param $frozen i32) (param $menu i32)
      (param $moving i32) (param $will i32) (param $x i32) (param $y i32)
      (result i32 i32 i32 i32)
    (if (local.get $x) (then (local.set $y (i32.const 0))))
    (if (i32.or (i32.or (i32.eqz (local.get $turn)) (local.get $frozen))
                (i32.or (local.get $menu) (i32.or (local.get $moving)
                  (i32.eqz (i32.or (local.get $x) (local.get $y))))))
      (then (return (i32.const 0) (i32.const 0) (i32.const 0) (local.get $turn))))
    (select (i32.const 1) (i32.const 2) (local.get $will))
    (local.get $x) (local.get $y) (i32.const 0))

  ;; Moving.AttemptMove, Player.OnCantMove and Player.AttemptMove.
  ;; Return 0 no mapped outcome, 1 start Waiter, 2 restore turn, 3 kick then Waiter.
  (func (export "moveResult") (param $moved i32) (param $onCantMove i32) (param $voidSpace i32) (result i32)
    (if (local.get $moved) (then (return (i32.const 1))))
    (if (i32.eqz (local.get $onCantMove)) (then (return (i32.const 0))))
    (select (i32.const 2) (i32.const 3) (local.get $voidSpace)))

  ;; Spikes.Spike, 060000a8. Returns new up flag and whether to schedule Hurt.
  (func (export "spike") (param $up i32) (param $static i32) (result i32 i32)
    (local $raise i32)
    (local.set $raise (i32.or (i32.eqz (local.get $up)) (local.get $static)))
    (local.get $raise) (local.get $raise))

  ;; Player.MinusWill, 06000076. UI side effects omitted.
  (func $minus (export "minusWill") (param $will i32) (result i32)
    (i32.sub (local.get $will) (i32.lt_s (local.get $will) (i32.const 50))))
  (func $charge (param $will i32) (result i32)
    (if (result i32) (i32.gt_s (local.get $will) (i32.const 0))
      (then (call $minus (local.get $will))) (else (local.get $will))))

  ;; Separate resumptions. Never assume which coroutine wakes up first.
  (func (export "waiterResume") (param $will i32) (param $scale f32) (param $lab i32)
      (result i32 f32)
    (call $charge (local.get $will))
    (select (f32.const 0.2) (local.get $scale)
      (i32.and (f32.lt (local.get $scale) (f32.const 0.2)) (i32.eqz (local.get $lab)))))
  (func (export "spiked") (param $will i32) (result i32 f32)
    (call $charge (local.get $will)) (f32.const 0.5))

  ;; Player.Advance 0600007e. Relative negative scene selector.
  (func (export "advance") (param $active i32) (param $n i32) (result i32)
    (select (local.get $n)
      (i32.add (i32.add (local.get $active) (i32.const 2)) (local.get $n))
      (i32.ge_s (local.get $n) (i32.const 0)))))
