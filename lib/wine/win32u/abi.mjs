/* The upstream table describes guest AMD64 syscall stubs. Service numbers
 * must not be inferred from host Windows exports or treated as globally valid. */
export function readWineWin32uAmd64Table(header) {
  const block = /#ifdef _WIN64\s*\n#define ALL_SYSCALLS\s*\\\r?\n([\s\S]*?)#else/.exec(header)?.[1];
  if (!block) throw Error("Pinned Wine Win32u AMD64 table not found");
  const services = new Map();
  let previous = 0x0fff;
  for (const line of block.trim().split(/\r?\n/)) {
    const entry = /^\s*SYSCALL_ENTRY\(\s*(0x[0-9a-f]+),\s*(\w+),\s*(\d+)\s*\)\s*\\?$/i.exec(line);
    if (!entry) throw Error("Unexpected Wine Win32u service row: " + line);
    const [, id, name, size] = entry;
    const number = Number(id), bytes = Number(size);
    if (number !== previous + 1 || bytes % 8 || services.has(name))
      throw Error("Unexpected Wine Win32u service layout: " + line);
    services.set(name, { number, argumentSlots: bytes / 8 });
    previous = number;
  }
  return services;
}

/* At a direct AMD64 syscall R10 holds the original RCX. The guest's
 * fifth argument is after the return address and four Win64 home slots.
 * This reads guest addresses only through a supplied checked accessor. */
export function readWineWin32uArguments(count, r10, rdx, r8, r9, rsp, readGuest64) {
  if (!Number.isSafeInteger(count) || count < 0) throw RangeError("Invalid Win32u argument count");
  const out = [r10, rdx, r8, r9].slice(0, count);
  for (let i = 4; i < count; i++)
    out.push(readGuest64(rsp + 0x28n + BigInt(i - 4) * 8n));
  return out;
}
