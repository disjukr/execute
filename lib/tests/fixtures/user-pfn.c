#include <windows.h>
#include <winternl.h>

NTSYSAPI NTSTATUS WINAPI RtlInitializeNtUserPfn(const void *, ULONG, const void *, ULONG,
                                               const void *, ULONG);
NTSYSAPI NTSTATUS WINAPI RtlRetrieveNtUserPfn(const void **, const void **, const void **);
NTSYSAPI NTSTATUS WINAPI RtlResetNtUserPfn(void);
NTSYSAPI LRESULT WINAPI NtdllDefWindowProc_A(HWND, UINT, WPARAM, LPARAM);
NTSYSAPI LRESULT WINAPI NtdllDefWindowProc_W(HWND, UINT, WPARAM, LPARAM);

static LRESULT CALLBACK default_a(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    return hwnd == (HWND)0x123456789abcULL && msg == 0x401 &&
           wparam == 0xabcde12345678ULL && lparam == -1234567890123LL ? 11 : 0;
}

static LRESULT CALLBACK default_w(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    return default_a(hwnd, msg, wparam, lparam) + 12;
}

/* NTUSER_WNDPROC_DEFWND in the upstream amd64 Pfn table. */
#define DEFAULT_PROC_SLOT 4
#define PFN_INVALID_PARAMETER ((NTSTATUS)0xc000000d)

void start(void)
{
    WNDPROC a[DEFAULT_PROC_SLOT + 1], w[DEFAULT_PROC_SLOT + 1];
    const WNDPROC *registered_a, *registered_w;
    const void *registered_workers;
    HWND hwnd = (HWND)0x123456789abcULL;

    for (unsigned i = 0; i <= DEFAULT_PROC_SLOT; i++)
    {
        a[i] = default_a;
        w[i] = default_w;
    }
    if (RtlRetrieveNtUserPfn((const void **)&registered_a, (const void **)&registered_w,
                            &registered_workers) != PFN_INVALID_PARAMETER)
        ExitProcess(1);
    if (RtlInitializeNtUserPfn(a, sizeof(a) - 1, w, sizeof(w), NULL, 0) != PFN_INVALID_PARAMETER)
        ExitProcess(2);
    if (RtlInitializeNtUserPfn(a, sizeof(a), w, sizeof(w), NULL, 0))
        ExitProcess(3);
    if (RtlInitializeNtUserPfn(a, sizeof(a), w, sizeof(w), NULL, 0) != PFN_INVALID_PARAMETER)
        ExitProcess(4);
    if (NtdllDefWindowProc_A(hwnd, 0x401, 0xabcde12345678ULL, -1234567890123LL) != 11 ||
        NtdllDefWindowProc_W(hwnd, 0x401, 0xabcde12345678ULL, -1234567890123LL) != 23)
        ExitProcess(5);
    if (RtlRetrieveNtUserPfn((const void **)&registered_a, (const void **)&registered_w,
                            &registered_workers) ||
        registered_a[DEFAULT_PROC_SLOT] != NtdllDefWindowProc_A ||
        registered_w[DEFAULT_PROC_SLOT] != NtdllDefWindowProc_W)
        ExitProcess(6);
    if (RtlResetNtUserPfn() || RtlResetNtUserPfn() != PFN_INVALID_PARAMETER)
        ExitProcess(7);
    ExitProcess(42);
}
