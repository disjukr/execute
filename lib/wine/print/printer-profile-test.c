#include "printer-profile.h"
#include "metadata.h"

static struct print_printer_provider guest_a, guest_b;
static const WCHAR name[] = L"PDF \ud55c\uae00";

static struct print_printer_profile make_profile(void)
{
    struct print_printer_profile profile;
    profile.device_id = 77;
    for (size_t i = 0; i < CCHDEVICENAME; ++i)
        profile.name[i] = i < sizeof(name) / sizeof(WCHAR) ? name[i] : 0xffff;
    profile.width_tenth_mm = 2159;
    profile.length_tenth_mm = 2794;
    profile.left_tenth_mm = 254;
    profile.top_tenth_mm = 127;
    profile.right_tenth_mm = 508;
    profile.bottom_tenth_mm = 254;
    profile.x_dpi = 300;
    profile.y_dpi = 600;
    return profile;
}

static int init(struct print_printer_handle *out)
{
    struct print_printer_profile p = make_profile();
    const size_t words = sizeof(name) / sizeof(WCHAR) - 1;
    if (print_printer_configure(&guest_a, 1, NULL) ||
        print_printer_open(&guest_a, name, words, out) != ERROR_INVALID_PRINTER_NAME ||
        print_printer_configure(&guest_a, 2, &p) != ERROR_BUSY) return 1;
    print_printer_shutdown(&guest_a);
    if (print_printer_configure(&guest_a, 1, &p) != ERROR_INVALID_PARAMETER) return 2;
    p.right_tenth_mm = p.width_tenth_mm - p.left_tenth_mm;
    if (print_printer_configure(&guest_a, 2, &p) != ERROR_INVALID_DATA) return 3;
    p = make_profile();
    p.name[0] = 0xd800; /* unpaired surrogate */
    if (print_printer_configure(&guest_a, 2, &p) != ERROR_INVALID_DATA) return 4;
    p = make_profile();
    p.name[0] = '\\'; /* not a local device name */
    if (print_printer_configure(&guest_a, 2, &p) != ERROR_INVALID_DATA) return 5;
    p = make_profile();
    if (print_printer_configure(&guest_a, 2, &p) || print_printer_configure(&guest_b, 2, &p)) return 6;
    p.name[0] = 'X';
    p.x_dpi = 1;
    if (print_printer_open(&guest_a, NULL, 0, out) != ERROR_INVALID_PRINTER_NAME ||
        print_printer_open(&guest_a, name, words - 1, out) != ERROR_INVALID_PRINTER_NAME ||
        print_printer_open(&guest_a, p.name, words, out) != ERROR_INVALID_PRINTER_NAME ||
        print_printer_open(&guest_a, name, words, out)) return 7;
    if (print_printer_get_profile(&guest_b, *out, &p) != ERROR_INVALID_HANDLE ||
        print_printer_close(&guest_b, *out) != ERROR_INVALID_HANDLE ||
        print_printer_get_profile(&guest_a, *out, &p) || p.device_id != 77 ||
        p.name[CCHDEVICENAME - 1] || p.x_dpi != 300 || p.y_dpi != 600) return 8;
    return 0;
}

static int metadata(struct print_printer_handle handle)
{
    _Alignas(PRINTER_INFO_4W) BYTE raw[256];
    volatile BYTE *view = raw;
    for (size_t i = 0; i < sizeof(raw); ++i) view[i] = 0xaa;
    DWORD needed = 0, size = sizeof(PRINTER_INFO_4W) + sizeof(name);
    if (print_printer_get_info(&guest_a, handle, 4, NULL, 0, &needed) != ERROR_INSUFFICIENT_BUFFER ||
        needed != size || print_printer_get_info(&guest_a, handle, 4, raw, needed - 1, &needed) != ERROR_INSUFFICIENT_BUFFER ||
        needed != size) return 1;
    for (size_t i = 0; i < sizeof(raw); ++i) if (view[i] != 0xaa) return 2;
    if (print_printer_get_info(&guest_a, handle, 4, raw + 1, size, &needed) != ERROR_INVALID_PARAMETER ||
        view[1] != 0xaa || print_printer_get_info(&guest_a, handle, 4, raw, size, &needed)) return 3;
    PRINTER_INFO_4W *info = (PRINTER_INFO_4W *)raw;
    if (info->pPrinterName != (WCHAR *)(info + 1) || info->pServerName ||
        info->Attributes != PRINTER_ATTRIBUTE_LOCAL || view[size] != 0xaa) return 4;
    for (size_t i = 0; i < sizeof(name) / sizeof(WCHAR); ++i)
        if (info->pPrinterName[i] != name[i]) return 5;
    const WCHAR driver_name[] = L"Execute raster PDF";
    size = sizeof(DRIVER_INFO_1W) + sizeof(driver_name);
    if (print_printer_get_driver(&guest_a, handle, 2, raw, sizeof(raw), &needed) != ERROR_INVALID_LEVEL ||
        needed != sizeof(PRINTER_INFO_4W) + sizeof(name) ||
        print_printer_get_driver(&guest_a, handle, 1, NULL, 0, &needed) != ERROR_INSUFFICIENT_BUFFER ||
        needed != size || print_printer_get_driver(&guest_a, handle, 1, raw, size, &needed)) return 6;
    DRIVER_INFO_1W *driver = (DRIVER_INFO_1W *)raw;
    if (driver->pName != (WCHAR *)(driver + 1)) return 7;
    for (size_t i = 0; i < sizeof(driver_name) / sizeof(WCHAR); ++i)
        if (driver->pName[i] != driver_name[i]) return 8;
    return 0;
}

static int physical_page(struct print_printer_handle handle)
{
    struct print_printer_metrics caps;
    DEVMODEW mode;
    struct print_devmode parsed;
    POINT dimensions;
    if (print_printer_get_metrics(&guest_a, handle, &caps) ||
        caps.sheet_pixels.cx != 2550 || caps.sheet_pixels.cy != 6600 ||
        caps.printable_pixels.left != 300 || caps.printable_pixels.top != 300 ||
        caps.printable_pixels.right != 1950 || caps.printable_pixels.bottom != 6000) return 1;
    if (print_printer_get_devmode(&guest_a, handle, &mode) ||
        !print_read_devmode(&mode, sizeof(mode), &parsed) || parsed.driver_bytes ||
        parsed.orientation != DMORIENT_PORTRAIT || mode.dmPrintQuality != 300 || mode.dmYResolution != 600 ||
        mode.dmDeviceName[4] != 0xd55c || !print_page_size(&parsed, 0, 0, 0, PSD_INTHOUSANDTHSOFINCHES, &dimensions) ||
        dimensions.x != 8500 || dimensions.y != 11000) return 2;
    return 0;
}

static int lifecycle(struct print_printer_handle first)
{
    struct print_printer_handle handles[PRINT_PRINTER_MAX_OPEN], next;
    const size_t words = sizeof(name) / sizeof(WCHAR) - 1;
    const struct print_printer_profile p = make_profile();
    handles[0] = first;
    for (size_t i = 1; i < PRINT_PRINTER_MAX_OPEN; ++i)
        if (print_printer_open(&guest_a, name, words, &handles[i])) return 1;
    next = first;
    if (print_printer_open(&guest_a, name, words, &next) != ERROR_TOO_MANY_OPEN_FILES ||
        next.generation != first.generation || print_printer_close(&guest_a, first) ||
        print_printer_close(&guest_a, first) != ERROR_INVALID_HANDLE ||
        print_printer_open(&guest_a, name, words, &next) || next.generation == first.generation) return 2;
    print_printer_shutdown(&guest_a);
    if (print_printer_close(&guest_a, next) != ERROR_INVALID_HANDLE ||
        print_printer_configure(&guest_a, 2, &p) != ERROR_INVALID_PARAMETER ||
        print_printer_configure(&guest_a, 3, &p) ||
        print_printer_open(&guest_a, name, words, &next) || next.generation != first.generation ||
        print_printer_close(&guest_a, first) != ERROR_INVALID_HANDLE ||
        print_printer_close(&guest_a, next)) return 3;
    print_printer_shutdown(&guest_a);
    print_printer_shutdown(&guest_b);
    return 0;
}

void start(void)
{
    struct print_printer_handle handle;
    int status = init(&handle);
    if (status) ExitProcess(10 + status);
    status = metadata(handle);
    if (status) ExitProcess(20 + status);
    status = physical_page(handle);
    if (status) ExitProcess(30 + status);
    status = lifecycle(handle);
    if (status) ExitProcess(50 + status);
    ExitProcess(42);
}
