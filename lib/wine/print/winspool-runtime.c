#include "printer-profile.h"
#include "../../process/process-services.h"

unsigned GuiRequest(HWND, unsigned, unsigned, unsigned *);
DWORD WINAPI print_winspool_configure(UINT64, const struct print_printer_profile *);
BOOL WINAPI ExecuteGetPrinterProfile(HANDLE, struct print_printer_profile *);

_Static_assert(sizeof(struct print_printer_profile) == 104, "guest printer wire ABI");

static DWORD query_profile(struct print_printer_profile *profile)
{
    return GuiRequest(NULL, GUI_GUEST_PRINT, GUEST_PRINT_PROFILE, (unsigned *)profile);
}

BOOL WINAPI print_winspool_open(LPWSTR, LPHANDLE, LPPRINTER_DEFAULTSW);
BOOL WINAPI print_winspool_close(HANDLE);
BOOL WINAPI print_winspool_get_driver(HANDLE, LPWSTR, DWORD, LPBYTE, DWORD, LPDWORD);

BOOL WINAPI OpenPrinterW(LPWSTR name, LPHANDLE printer, LPPRINTER_DEFAULTSW defaults)
{
    /* Wine's OpenPrinter2W overwrites the output with a null failed handle. */
    if (printer) *printer = NULL;
    if (!printer) return print_winspool_open(name, printer, defaults);
    struct print_printer_profile profile;
    if (!query_profile(&profile))
        print_winspool_configure(1, &profile);
    return print_winspool_open(name, printer, defaults);
}

BOOL WINAPI ClosePrinter(HANDLE printer)
{
    return print_winspool_close(printer);
}

BOOL WINAPI GetDefaultPrinterW(LPWSTR name, LPDWORD chars)
{
    if (!chars) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    struct print_printer_profile profile;
    if (query_profile(&profile)) { SetLastError(ERROR_FILE_NOT_FOUND); return FALSE; }
    DWORD needed = 1;
    while (needed <= CCHDEVICENAME && profile.name[needed - 1]) needed++;
    if (needed > CCHDEVICENAME) { SetLastError(ERROR_INVALID_DATA); return FALSE; }
    DWORD capacity = *chars;
    *chars = needed;
    if (!name || capacity < needed) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    for (DWORD i = 0; i < needed; ++i) name[i] = profile.name[i];
    return TRUE;
}

BOOL WINAPI GetPrinterDriverW(HANDLE printer, LPWSTR environment, DWORD level, LPBYTE data,
                              DWORD capacity, LPDWORD needed)
{
    return print_winspool_get_driver(printer, environment, level, data, capacity, needed);
}
