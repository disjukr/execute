// SPDX-License-Identifier: MIT

///|
test "packed execution weights saturate each field without leaking between blocks" {
  let row : @ir.BlockWeight = {
    visits: 1024,
    size: 50,
    slow: true,
    taken: 601,
    samples: 800,
  }
  let word = row.pack(4095)
  assert_eq(word & 4095UL, 4095UL)
  assert_eq(@ir.BlockWeight::unpack(word), Some(row))
  let long : @ir.BlockWeight = {
    visits: 16384,
    size: 512,
    slow: false,
    taken: 99999,
    samples: 100000,
  }
  let limited : @ir.BlockWeight = {
    visits: 16383,
    size: 255,
    slow: false,
    taken: 16383,
    samples: 16383,
  }
  assert_eq(@ir.BlockWeight::unpack(long.pack(0)), Some(limited))
  assert_true(@ir.BlockWeight::unpack(0UL) is None)
  assert_true(@ir.BlockWeight::unpack(word | (1UL << 63)) is None)
  assert_true(@ir.BlockWeight::unpack({ ..row, samples: 1, }.pack(0)) is None)
}
