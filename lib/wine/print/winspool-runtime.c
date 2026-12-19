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
DWORD print_winspool_devmode(HANDLE, LPCWSTR, const DEVMODEW *, DEVMODEW *);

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

static DWORD read_mode(HANDLE printer, LPCWSTR name, const DEVMODEW *input, DEVMODEW *output)
{
    if (printer) return print_winspool_devmode(printer,name,input,output);
    if (!OpenPrinterW((LPWSTR)name,&printer,NULL)) return GetLastError();
    DWORD status=print_winspool_devmode(printer,name,input,output);
    ClosePrinter(printer);
    return status;
}

LONG WINAPI DocumentPropertiesW(HWND owner, HANDLE printer, LPWSTR name, DEVMODEW *out,
                                DEVMODEW *in, DWORD flags)
{
    DEVMODEW scratch;
    DWORD status;
    if (flags & ~(DM_IN_BUFFER|DM_OUT_BUFFER)) status=ERROR_NOT_SUPPORTED;
    else if (((flags&DM_IN_BUFFER) && !in) || ((flags&DM_OUT_BUFFER) && !out))
        status=ERROR_INVALID_PARAMETER;
    else status=read_mode(printer,name,flags&DM_IN_BUFFER ? in : NULL,
                          flags&DM_OUT_BUFFER ? out : &scratch);
    if (status) { SetLastError(status); return -1; }
    return flags ? IDOK : sizeof(DEVMODEW);
}

/* A single, fixed portrait form supplied by the guest printer profile.
 * Array selectors count entries when the caller passes a NULL buffer. */
int WINAPI print_winspool_capabilities(LPCWSTR name, LPCWSTR port, WORD query, LPWSTR output,
                                        const DEVMODEW *input)
{
    DEVMODEW mode;
    DWORD status=(port && *port) ? ERROR_NOT_SUPPORTED : read_mode(NULL,name,input,&mode);
    if (status) { SetLastError(status); return -1; }
    switch (query) {
    case DC_FIELDS: return mode.dmFields;
    case DC_SIZE: return mode.dmSize;
    case DC_EXTRA: return mode.dmDriverExtra;
    case DC_VERSION: return mode.dmSpecVersion;
    case DC_DRIVER: return mode.dmDriverVersion;
    case DC_DUPLEX: case DC_COLLATE: case DC_ORIENTATION: return 0;
    case DC_COPIES: case DC_COLORDEVICE: return 1;
    case DC_MINEXTENT: case DC_MAXEXTENT:
        return MAKELONG(mode.dmPaperWidth,mode.dmPaperLength);
    case DC_ENUMRESOLUTIONS:
        if (output) {
            ((LONG *)output)[0]=mode.dmPrintQuality;
            ((LONG *)output)[1]=mode.dmYResolution;
        }
        return 1;
    case DC_PAPERSIZE:
        if (output) {
            ((POINT *)output)->x=mode.dmPaperWidth;
            ((POINT *)output)->y=mode.dmPaperLength;
        }
        return 1;
    case DC_PAPERS:
        if (output) *(WORD *)output=DMPAPER_USER;
        return 1;
    case DC_PAPERNAMES:
        if (output) {
            static const WCHAR form[]=L"Custom";
            for (unsigned i=0;i<ARRAYSIZE(form);i++) output[i]=form[i];
        }
        return 1;
    default:
        SetLastError(ERROR_NOT_SUPPORTED);
        return -1;
    }
}

BOOL WINAPI EnumPrintersW(DWORD flags, LPWSTR name, DWORD level, LPBYTE data,
                          DWORD capacity, LPDWORD needed, LPDWORD returned)
{
    /* Level 4 queries local queues and established connections. We have
     * at most one local queue and no remote print server or connections. */
    if (needed) *needed = 0;
    if (returned) *returned = 0;
    DWORD status = ERROR_SUCCESS;
    if (!needed || !returned) status = ERROR_INVALID_PARAMETER;
    else if (level != 4) status = ERROR_INVALID_LEVEL;
    else if (!flags || (flags & ~(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS))) status = ERROR_INVALID_FLAGS;
    else if (flags & PRINTER_ENUM_LOCAL) {
        struct print_printer_profile profile;
        status = query_profile(&profile);
        if (status == ERROR_INVALID_PRINTER_NAME) status = ERROR_SUCCESS;
        else if (status == ERROR_SUCCESS) {
            status = print_printer_info_4(&profile, data, capacity, needed);
            if (status == ERROR_SUCCESS) *returned = 1;
        }
    }
    SetLastError(status);
    return status == ERROR_SUCCESS;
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
