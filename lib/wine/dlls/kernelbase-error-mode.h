/* Wine keeps a raw UINT per process (ntdll/unix/process.c, class
 * ProcessDefaultHardErrorMode). The compact PE's writable section is shared
 * by guest threads, but independently mapped by each new guest process.
 * This stores the mode, not NT hard-error policy or Windows child inheritance. */
static UINT process_error_mode;

UINT WINAPI GetErrorMode(void)
{
    return __atomic_load_n(&process_error_mode, __ATOMIC_RELAXED);
}

UINT WINAPI SetErrorMode(UINT mode)
{
    return __atomic_exchange_n(&process_error_mode, mode, __ATOMIC_RELAXED);
}
