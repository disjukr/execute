// SPDX-License-Identifier: MIT
// Optional Win64 hardware probe. Only the test buffer spans the two pages.
// Different cores can skip the page check for a suppressed x87 store, or
// write part of a ten-byte operand before faulting. Report both observations.
// After retry, the destination and status must match a normal store.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static unsigned char *boundary;
static volatile LONG faulted, partial;

static LONG CALLBACK observe(EXCEPTION_POINTERS *exception)
{
  const EXCEPTION_RECORD *record = exception->ExceptionRecord;
  if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
      record->NumberParameters < 2 || record->ExceptionInformation[0] != 1 ||
      record->ExceptionInformation[1] - (uintptr_t)boundary >= 10 || faulted)
    return EXCEPTION_CONTINUE_SEARCH;
  faulted = 1;
  // Inspect only the writable prefix, before allowing the instruction to retry.
  for (int i = -10; i < 0; ++i)
    if (boundary[i] != 0x5a) partial = 1;
  DWORD old;
  if (!VirtualProtect(boundary, 4096, PAGE_READWRITE, &old))
    return EXCEPTION_CONTINUE_SEARCH;
  return EXCEPTION_CONTINUE_EXECUTION;
}

// All instructions are fixed at build time. Read the status before any
// waiting instruction and reset the stack before returning to C.
#define STORE(id, op) case id: \
  __asm__ volatile("fninit\n\tfldcw (%[cw])\n\tfldt (%[src])\n\t" \
                   "test %[empty],%[empty]\n\tjz 1f\n\tffree %%st(0)\n\t1:\n\t" \
                   op " (%[dst])\n\tfnstsw %%ax\n\tfninit" \
                   : "=&a"(status) \
                   : [empty]"r"(empty), [cw]"r"(&control), [src]"r"(src), [dst]"r"(dst) \
                   : "memory", "cc", "st", "st(1)", "st(2)", "st(3)", \
                     "st(4)", "st(5)", "st(6)", "st(7)"); \
  break

static uint16_t store(unsigned op, unsigned char *dst, uint16_t control,
                      const unsigned char *src, int empty)
{
  uint16_t status;
  switch (op) {
    STORE(0, "fstpt");  STORE(1, "fstps");   STORE(2, "fstpl");
    STORE(3, "fistpl"); STORE(4, "fistpll"); STORE(5, "fistps");
    STORE(6, "fsts");   STORE(7, "fstl");    STORE(8, "fistl");
    STORE(9, "fists");  STORE(10, "fbstp");  STORE(11, "fisttps");
    STORE(12, "fisttpl"); STORE(13, "fisttpll");
    default: ExitProcess(4);
  }
  return status;
}

static int check(unsigned cpu)
{
  static const unsigned widths[] = {10,4,8,4,8,2,4,8,4,2,10,2,4,8};
  static const uint16_t controls[] = {
    0x37f,0x35f,0x37e,0x340,0x077,0x06f,0x77f,0xb7f,0xf7f,
  };
  static const struct { uint64_t sig; uint16_t exp; } inputs[] = {
    {0x800000c000000000ULL,0x3fff}, {UINT64_MAX,0x7ffe},
    {0x8000000000000001ULL,0x7fff}, {1,0}, {0x8000000000000401ULL,0x4000},
    {0x8000000000000000ULL,0x8001}, {0,0}, // Last entry uses an empty ST(0).
  };
  unsigned cases = 0, faults = 0, prefixes = 0;
  for (unsigned op = 0; op < ARRAYSIZE(widths); ++op)
    for (unsigned n = 1; n < widths[op]; ++n)
      for (unsigned c = 0; c < ARRAYSIZE(controls); ++c)
        for (unsigned i = 0; i < ARRAYSIZE(inputs); ++i) {
          unsigned char src[10], expected[16];
          memcpy(src, &inputs[i].sig, 8);
          memcpy(src + 8, &inputs[i].exp, 2);
          int empty = i == ARRAYSIZE(inputs) - 1;
          memset(expected, 0x5a, sizeof(expected));
          uint16_t ordinary = store(op, expected, controls[c], src, empty);
          memset(boundary - 16, 0x5a, 32);
          DWORD old;
          if (!VirtualProtect(boundary, 4096, PAGE_READONLY, &old)) return 5;
          faulted = partial = 0;
          uint16_t actual = store(op, boundary - n, controls[c], src, empty);
          if (!VirtualProtect(boundary, 4096, PAGE_READWRITE, &old)) return 6;
          if (ordinary != actual || memcmp(expected, boundary - n, sizeof(expected))) {
            fprintf(stderr, "CPU %u op %u prefix %u control %x input %u\n",
                    cpu, op, n, controls[c], i);
            return 7;
          }
          ++cases;
          faults += faulted;
          prefixes += partial;
        }
  printf("CPU %u   %u stores   %u write faults   %u partial prefixes\n",
         cpu, cases, faults, prefixes);
  return 0;
}

int main(void)
{
  DWORD_PTR available, system;
  if (!GetProcessAffinityMask(GetCurrentProcess(), &available, &system)) return 1;
  unsigned char *p = VirtualAlloc(NULL, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!p) return 2;
  boundary = p + 4096;
  void *handler = AddVectoredExceptionHandler(1, observe);
  if (!handler) {
    VirtualFree(p, 0, MEM_RELEASE);
    return 3;
  }
  int result = 0;
  for (unsigned i = 0; i < 8 * sizeof(available); ++i) {
    DWORD_PTR mask = (DWORD_PTR)1 << i;
    if (!(available & mask)) continue;
    DWORD_PTR previous = SetThreadAffinityMask(GetCurrentThread(), mask);
    if (!previous) {
      result = 8;
      break;
    }
    result = check(i);
    if (!SetThreadAffinityMask(GetCurrentThread(), previous)) result = 9;
    if (result) break;
  }
  RemoveVectoredExceptionHandler(handler);
  VirtualFree(p, 0, MEM_RELEASE);
  return result;
}
