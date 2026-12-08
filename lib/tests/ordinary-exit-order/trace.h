/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <stdint.h>

enum phase { fresh, tls_attach, dll_attach, entered, fls_enter, fls_leave, tls_detach, dll_detach };
enum { target_exit_code=0x92345678u, sibling_exit_code=0x87654u, terminal_exit_code=43u };
struct trace {
    volatile LONG phase, error, release_fls, release_sibling, sibling_started;
    DWORD main_id, target_id, sibling_id, fls_slot;
};
static inline LONG observe(volatile LONG *p) { return InterlockedCompareExchange(p,0,0); }
static inline void advance(struct trace *s, LONG from, LONG to) {
    if (InterlockedCompareExchange(&s->phase,to,from)!=from) InterlockedExchange(&s->error,1);
}
__declspec(dllimport) int _cputs(const char *);
