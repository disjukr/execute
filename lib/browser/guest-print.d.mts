import type { ExecutePrinter } from "./launch.js";

export function guestPrint(provider: ExecutePrinter, signal: AbortSignal): {
  close(pid?: number, reason?: unknown): void;
  request(pid: number, request: { action: number; dc?: number; title?: string; bytes?: Uint8Array }):
    Promise<{ status: number; profile?: Uint8Array }>;
};
