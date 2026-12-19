#include "printer-profile.h"
#include <winternl.h>

/* The embedding provides a virtual profile explicitly. The public
 * Winspool ABI has no path to configure or register a printer. */
#if !defined(_WIN64)
#error "The opt-in printer ABI fixture currently supports AMD64 only"
#endif

NTSYSAPI LONG WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
NTSYSAPI LONG WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);

static RTL_CRITICAL_SECTION lock = {.LockCount = -1};
static struct print_printer_provider provider;
static struct handle_slot {
    HANDLE value;
    struct print_printer_handle handle;
} slots[PRINT_PRINTER_MAX_OPEN];
static uint32_t next_handle = 1;

DWORD WINAPI print_winspool_configure(uint64_t epoch, const struct print_printer_profile *profile)
{
    RtlEnterCriticalSection(&lock);
    const DWORD status = print_printer_configure(&provider, epoch, profile);
    RtlLeaveCriticalSection(&lock);
    return status;
}

void WINAPI print_winspool_shutdown(void)
{
    RtlEnterCriticalSection(&lock);
    print_printer_shutdown(&provider);
    for (size_t i = 0; i < PRINT_PRINTER_MAX_OPEN; ++i) slots[i].value = NULL;
    RtlLeaveCriticalSection(&lock);
}

static BOOL finish(DWORD status)
{
    if (!status) return TRUE;
    SetLastError(status);
    return FALSE;
}

static BOOL bounded_name(const WCHAR *text, size_t max, UNICODE_STRING *out)
{
    if (!text) return FALSE;
    for (size_t i = 0; i < max; ++i) {
        if (!text[i]) {
            out->Length = i * sizeof(WCHAR);
            out->MaximumLength = (i + 1) * sizeof(WCHAR);
            out->Buffer = (WCHAR *)text;
            return TRUE;
        }
    }
    return FALSE;
}

static BOOL equal_name(const WCHAR *a, const WCHAR *b, size_t max)
{
    UNICODE_STRING left, right;
    if (!bounded_name(a, max, &left) || !bounded_name(b, max, &right) || left.Length != right.Length)
        return FALSE;
    /* This isolated guest has no exported ordinal NLS comparison. Match ASCII
     * case insensitively and preserve configured non-ASCII units exactly. */
    for (size_t i = 0; i < left.Length / sizeof(WCHAR); ++i) {
        WCHAR lhs = a[i], rhs = b[i];
        if (lhs >= 'a' && lhs <= 'z') lhs -= 'a' - 'A';
        if (rhs >= 'a' && rhs <= 'z') rhs -= 'a' - 'A';
        if (lhs != rhs) return FALSE;
    }
    return TRUE;
}

/* A virtual printer exposes exactly one configuration. Only accept input
 * settings that the backing page surface can actually reproduce. */
static DWORD validate_mode(const DEVMODEW *mode)
{
    const struct print_printer_profile *p=&provider.profile;
    if (!mode) return ERROR_SUCCESS;
    if (mode->dmSize!=sizeof(*mode) || mode->dmDriverExtra) return ERROR_INVALID_DATA;
    const DWORD fields=mode->dmFields;
    if ((fields & ~(DM_ORIENTATION|DM_PAPERWIDTH|DM_PAPERLENGTH|DM_PRINTQUALITY|DM_YRESOLUTION)) ||
        ((fields&DM_ORIENTATION) && mode->dmOrientation!=DMORIENT_PORTRAIT) ||
        ((fields&DM_PAPERWIDTH) && mode->dmPaperWidth!=p->width_tenth_mm) ||
        ((fields&DM_PAPERLENGTH) && mode->dmPaperLength!=p->length_tenth_mm) ||
        ((fields&DM_PRINTQUALITY) && mode->dmPrintQuality!=p->x_dpi) ||
        ((fields&DM_YRESOLUTION) && mode->dmYResolution!=p->y_dpi))
        return ERROR_NOT_SUPPORTED;
    return ERROR_SUCCESS;
}

static DWORD open_local(LPWSTR name, LPHANDLE result, LPPRINTER_DEFAULTSW defaults)
{
    if (!provider.active || !provider.profile.device_id ||
        !equal_name(name, provider.profile.name, CCHDEVICENAME)) return ERROR_INVALID_PRINTER_NAME;

    if (defaults) {
        if (defaults->DesiredAccess & ~(PRINTER_ACCESS_USE | READ_CONTROL)) return ERROR_ACCESS_DENIED;
        if (defaults->pDatatype) return ERROR_NOT_SUPPORTED;
        DWORD status=validate_mode(defaults->pDevMode);
        if (status) return status;
    }

    if (!next_handle) return ERROR_TOO_MANY_OPEN_FILES;
    for (size_t i = 0; i < PRINT_PRINTER_MAX_OPEN; ++i) {
        if (slots[i].value) continue;
        UNICODE_STRING canonical;
        if (!bounded_name(provider.profile.name, CCHDEVICENAME, &canonical)) return ERROR_INVALID_DATA;
        const DWORD status = print_printer_open(&provider, canonical.Buffer, canonical.Length / sizeof(WCHAR),
                                                &slots[i].handle);
        if (status) return status;
        slots[i].value = (HANDLE)(uintptr_t)(UINT64_C(0x4558505200000000) | next_handle++);
        *result = slots[i].value;
        return ERROR_SUCCESS;
    }
    return ERROR_TOO_MANY_OPEN_FILES;
}

BOOL WINAPI print_winspool_open(LPWSTR name, LPHANDLE result, LPPRINTER_DEFAULTSW defaults)
{
    if (!result) return finish(ERROR_INVALID_PARAMETER);
    RtlEnterCriticalSection(&lock);
    const DWORD status = open_local(name, result, defaults);
    RtlLeaveCriticalSection(&lock);
    return finish(status);
}

static struct handle_slot *lookup(HANDLE printer)
{
    if (!printer) return NULL;
    for (size_t i = 0; i < PRINT_PRINTER_MAX_OPEN; ++i)
        if (slots[i].value == printer) return &slots[i];
    return NULL;
}

BOOL WINAPI ExecuteGetPrinterProfile(HANDLE printer, struct print_printer_profile *profile)
{
    RtlEnterCriticalSection(&lock);
    DWORD status = !profile ? ERROR_INVALID_PARAMETER :
        lookup(printer) ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
    if (!status) *profile = provider.profile;
    RtlLeaveCriticalSection(&lock);
    return finish(status);
}

DWORD print_winspool_devmode(HANDLE printer, LPCWSTR name, const DEVMODEW *input, DEVMODEW *output)
{
    RtlEnterCriticalSection(&lock);
    struct handle_slot *slot=lookup(printer);
    DWORD status=ERROR_SUCCESS;
    if (!slot) status=ERROR_INVALID_HANDLE;
    else if (name && !equal_name(name,provider.profile.name,CCHDEVICENAME)) status=ERROR_INVALID_PRINTER_NAME;
    else status=validate_mode(input);
    if (!status) status=print_printer_get_devmode(&provider,slot->handle,output);
    RtlLeaveCriticalSection(&lock);
    return status;
}

BOOL WINAPI print_winspool_close(HANDLE printer)
{
    RtlEnterCriticalSection(&lock);
    struct handle_slot *slot = lookup(printer);
    const DWORD status = slot ? print_printer_close(&provider, slot->handle) : ERROR_INVALID_HANDLE;
    if (!status) slot->value = NULL;
    RtlLeaveCriticalSection(&lock);
    return finish(status);
}

BOOL WINAPI print_winspool_get_driver(HANDLE printer, LPWSTR environment, DWORD level, LPBYTE bytes,
                                     DWORD capacity, LPDWORD needed)
{
    RtlEnterCriticalSection(&lock);
    struct handle_slot *slot = lookup(printer);
    DWORD status;
    if (!slot) status = ERROR_INVALID_HANDLE;
    else if (environment && !equal_name(environment, L"Windows x64", 12)) status = ERROR_INVALID_ENVIRONMENT;
    else status = print_printer_get_driver(&provider, slot->handle, level, bytes, capacity, needed);
    RtlLeaveCriticalSection(&lock);
    return finish(status);
}

BOOL WINAPI print_winspool_get_info(HANDLE printer, DWORD level, LPBYTE bytes, DWORD capacity, LPDWORD needed)
{
    RtlEnterCriticalSection(&lock);
    struct handle_slot *slot = lookup(printer);
    const DWORD status = slot ? print_printer_get_info(&provider, slot->handle, level, bytes, capacity, needed)
                              : ERROR_INVALID_HANDLE;
    RtlLeaveCriticalSection(&lock);
    return finish(status);
}
