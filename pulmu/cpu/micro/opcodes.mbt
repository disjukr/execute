// SPDX-License-Identifier: MIT

///|
/// The engine and the build-time dispatch generator share these tags.
/// A general instruction is an immutable, straight-line program. Operand
/// numbers below SLOTS refer to the incoming frame. Larger numbers
/// refer to temporary results and never hold architectural state.
pub const LITERAL = 0

///|
pub const COPY = 1

///|
pub const ADD = 2

///|
pub const MUL = 3

///|
pub const SUB = 4

///|
pub const AND = 5

///|
pub const OR = 6

///|
pub const XOR = 7

///|
pub const SHL = 8

///|
pub const SHR = 9

///|
pub const SAR = 10

///|
pub const EQ = 11

///|
pub const LT = 12

///|
pub const SELECT = 13

///|
pub const BIT = 14

///|
pub const PARITY = 15

///|
pub const AUX = 16

///|
pub const OVERFLOW = 17

///|
pub const CLZ = 18

///|
pub const CTZ = 19

///|
pub const POPCNT = 20

///|
pub const SIGN_EXTEND = 21

///|
pub const QUOTIENT = 22

///|
pub const CARRY = 23

///|
pub const BORROW = 24

///|
pub const BSWAP = 25

///|
pub const ASSIST = 26

///|
pub const FLOAT = 27

///|
pub const META = 28

///|
pub const FLOAT4 = 29

///|
pub const LOW = 30

///|
pub const HIGH = 31

///|
pub const BINARY_FLOAT = 32

///|
pub const DOUBLE = 33

///|
pub const SWIZZLE = 34

///|
pub const SHUFFLE = 35

///|
pub const NARROW = 36

///|
pub const MOVE_MASK = 37

///|
pub const PACKED_SHIFT = 38

///|
pub const LANES = 39

///|
pub const SKIP = 40

///|
pub const TRAP = 41

///|
pub const CHECK = 42

///|
pub const LOAD = 43

///|
pub const STORE = 44

///|
pub const COMMIT = 45

///|
pub const END = 46

///|
pub const COUNT = 47

///|
pub const WORDS = 3

///|
pub const STRIDE = 16
