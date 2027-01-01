// SPDX-License-Identifier: MIT

///|
/// A CPU-local instruction stream contains triples of i64 words. The
/// first carries the opcode, two slot numbers, width, addressing mode,
/// detail and byte length. The next two are literal operands. The
/// stream never holds a host address, a frame or a reference to code.
pub const HANDLER = 0

///|
pub const NOP = 1

///|
pub const COPY = 2

///|
pub const SET = 3

///|
pub const GO = 4

///|
pub const LOAD = 5

///|
pub const STORE = 6

///|
pub const STORE_IMM = 7

///|
pub const ADDR = 8

///|
pub const PUSH = 9

///|
pub const POP = 10

///|
pub const CALL = 11

///|
pub const RETURN = 12

///|
pub const INDIRECT = 13

///|
pub const PUSH_IP = 14

///|
pub const INDIRECT_MEM = 15

///|
pub const CALL_MEM = 16

///|
pub const BRANCH = 17

///|
pub const DECODE = 18

///|
pub const ALU = 19

///|
pub const SHIFT = 20

///|
pub const FIELD = 21

///|
pub const WIDE_LOAD = 22

///|
pub const WIDE_STORE = 23

///|
pub const WIDE_COPY = 24

///|
pub const LANE_LOAD = 25

///|
pub const LANE_COPY = 26

///|
pub const SHUFFLE = 27

///|
pub const VECTOR_LOGIC = 28

///|
pub const CMOV = 29

///|
pub const SETCC = 30

///|
pub const FLOAT = 31

///|
pub const FLOAT4 = 32

///|
pub const TRANSFER = 33

///|
pub const SYSTEM = 34

///|
pub const TRAP = 35

///|
pub const COMPARE_FLOAT = 36

///|
pub const PRODUCT = 37

///|
pub const TEST_REG = 38

///|
pub const CALL32 = 39

///|
pub const RETURN32 = 40

///|
pub const PUSH_IP32 = 41

///|
pub const PUSH32 = 42

///|
pub const POP32 = 43

///|
pub const PUSH_IMM32 = 44

///|
pub const PUSH_MEM32 = 45

///|
pub const INDIRECT32 = 46

///|
pub const INDIRECT_MEM32 = 47

///|
pub const CALL_MEM32 = 48

///|
pub const TRANSFER32 = 49

///|
pub const FLD32 = 50

///|
pub const FST32 = 51

///|
pub const X87_REG = 52

///|
pub const X87_ARITH = 53

///|
pub const FLD64 = 54

///|
pub const FST64 = 55

///|
pub const FILD32 = 56

///|
/// Non-LOCK dword arithmetic with a memory destination. A split,
/// unavailable lease or missing read/write tag can retry before use.
pub const UPDATE32 = 57

///|
/// Word-sized x87 transfers and dword MXCSR transfers share
/// the ordinary address and slot fields. Only FLDCW waits.
pub const CONTROL_LOAD = 58

///|
pub const CONTROL_STORE = 59

///|
pub const FWAIT = 60

///|
/// Integer destination width in bytes, pop and truncation in a.
/// The last operand holds the largest positive destination.
pub const FIST = 61

///|
pub const COUNT = 62

///|
/// Low four bits are the arithmetic opcode. ST(0) is the first
/// operand until REVERSE; the peer can also receive the result.
pub const FP_PEER = 16

///|
pub const FP_REVERSE = 32

///|
pub const FP_DROP = 64

///|
pub const FP_MEMORY = 128

///|
/// X87_ARITH comparisons use the spare bits of b. The peer stays
/// in bits 1..3. A second pop implies the peer is ST(1).
pub const FP_TEST_ZERO = 16

///|
pub const FP_EFLAGS = 32

///|
pub const FP_DROP_PAIR = 64

///|
/// X87_REG stores an action in a and twice the logical ST index in b.
/// Zero reads the status word. The push actions precede the peer copies,
/// followed by the two sign operations.
pub const FP_STATUS = 0

///|
pub const FP_DUP = 1

///|
pub const FP_ONE = 2

///|
pub const FP_ZERO = 3

///|
pub const FP_SWAP = 4

///|
pub const FP_PUT = 5

///|
pub const FP_POP = 6

///|
pub const FP_SIGN = 7

///|
pub const FP_ABS = 8

///|
/// Integer detail bits. The low three select the calculation independently
/// of carry input, flag writes and destination. The immediate always
/// follows the address bias so a memory comparison can use both.
pub const ADD = 0

///|
pub const SUB = 1

///|
pub const AND = 2

///|
pub const OR = 3

///|
pub const XOR = 4

///|
pub const FLAGS_ONLY = 8

///|
pub const KEEP_CF = 16

///|
pub const USE_CF = 32

///|
/// Retain the incoming flags. For a register ALU, a nonzero mode
/// limits this to slices longer than that many instructions.
pub const KEEP_FLAGS = 64

///|
pub const NEGATE = 128

///|
pub const IMMEDIATE = 256

///|
pub const MEMORY_LEFT = 512

///|
pub const MEMORY_RIGHT = 1024

///|
pub const HIGH_LEFT = 2048

///|
pub const HIGH_RIGHT = 4096

///|
/// Consume an immediately following JZ/JNZ if another step is available.
pub const FOLLOW_ZERO = 8192

///|
pub const INVERT_ZERO = 16384

///|
/// Register ADC/SBB reads the private carry supplied by an earlier
/// operation in the same prepared block.
pub const LOCAL_CF = 32768

///|
/// Register ALU displacement when KEEP_FLAGS is conditional. Bits 0
/// and 6 request an architectural CF or ZF. Bit 1 forwards CF instead.
pub const FORWARD_CF : UInt64 = 2UL

///|
pub fn encode(
  op : Int32,
  length : Int32,
  a~ : Int32 = 0,
  b~ : Int32 = 0,
  width~ : Int32 = 0,
  mode~ : Int32 = 0,
  detail~ : Int32 = 0,
) -> UInt64 {
  op.to_uint64() |
  (a.to_uint64() << 8) |
  (b.to_uint64() << 16) |
  (width.to_uint64() << 24) |
  (mode.to_uint64() << 32) |
  (detail.to_uint64() << 44) |
  (length.to_uint64() << 60)
}
