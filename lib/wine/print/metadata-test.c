#include "metadata.h"
#include <stdint.h>

static void clear(volatile BYTE *p, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i) p[i] = 0;
}

static int devmode_and_page(void)
{
    /* LE Win32 layout, including private trailing bytes, deliberately unaligned. */
    BYTE backing[1 + sizeof(DEVMODEW) + 2], *raw = backing + 1;
    const size_t header = offsetof(DEVMODEW, dmFields) + sizeof(DWORD);
    struct print_devmode parsed;
    POINT size = {777, 888};

    clear(raw, sizeof(backing) - 1);
    raw[offsetof(DEVMODEW, dmSize)] = (BYTE)sizeof(DEVMODEW);
    raw[offsetof(DEVMODEW, dmDriverExtra)] = 2;
    raw[offsetof(DEVMODEW, dmFields)] = DM_ORIENTATION | DM_PAPERSIZE | DM_PAPERWIDTH;
    raw[offsetof(DEVMODEW, dmOrientation)] = DMORIENT_LANDSCAPE;
    raw[offsetof(DEVMODEW, dmPaperSize)] = DMPAPER_A4;
    raw[offsetof(DEVMODEW, dmPaperWidth)] = 0xfc; /* custom 2300 tenths mm */
    raw[offsetof(DEVMODEW, dmPaperWidth) + 1] = 8;
    if (!print_read_devmode(raw, sizeof(backing) - 1, &parsed) ||
        parsed.public_bytes != sizeof(DEVMODEW) || parsed.driver_bytes != 2 ||
        parsed.orientation != DMORIENT_LANDSCAPE || parsed.paper != DMPAPER_A4 ||
        parsed.width_tenth_mm != 2300 || parsed.length_tenth_mm != 0) return 1;

    if (!print_page_size(&parsed, 2100, 2970, DMORIENT_PORTRAIT, PSD_INHUNDREDTHSOFMILLIMETERS, &size) ||
        size.x != 29700 || size.y != 23000 ||
        !print_page_size(NULL, 2159, 2794, DMORIENT_PORTRAIT, PSD_INTHOUSANDTHSOFINCHES, &size) ||
        size.x != 8500 || size.y != 11000 ||
        !print_page_size(NULL, 2100, 2970, DMORIENT_PORTRAIT, PSD_INTHOUSANDTHSOFINCHES, &size) ||
        size.x != 8268 || size.y != 11693) return 2;

    if (print_page_size(NULL, 2159, 2794, DMORIENT_PORTRAIT, 0, &size) ||
        print_page_size(NULL, 2159, 2794, DMORIENT_PORTRAIT,
                        PSD_INHUNDREDTHSOFMILLIMETERS | PSD_INTHOUSANDTHSOFINCHES, &size) ||
        print_page_size(NULL, INT32_MAX, 2794, DMORIENT_PORTRAIT, PSD_INHUNDREDTHSOFMILLIMETERS, &size) ||
        print_page_size(NULL, 2159, 2794, 0, PSD_INHUNDREDTHSOFMILLIMETERS, &size) ||
        size.x != 8268 || size.y != 11693) return 3;

    if (print_read_devmode(raw, header - 1, &parsed) ||
        print_read_devmode(raw, sizeof(backing) - 2, &parsed) ||
        parsed.width_tenth_mm != 2300) return 4;
    raw[offsetof(DEVMODEW, dmSize)] = (BYTE)header;
    if (print_read_devmode(raw, sizeof(backing) - 1, &parsed)) return 5;
    raw[offsetof(DEVMODEW, dmSize)] = (BYTE)sizeof(DEVMODEW);
    raw[offsetof(DEVMODEW, dmOrientation)] = 3;
    if (print_read_devmode(raw, sizeof(backing) - 1, &parsed)) return 6;
    raw[offsetof(DEVMODEW, dmOrientation)] = DMORIENT_LANDSCAPE;
    raw[offsetof(DEVMODEW, dmPaperWidth) + 1] = 0xff;
    if (print_read_devmode(raw, sizeof(backing) - 1, &parsed)) return 7;
    return 0;
}

static int devnames(void)
{
    BYTE backing[128], *raw = backing + 1;
    struct print_devnames view;
    /* Caller-supplied metadata, not a registered device or driver. */
    const struct print_name driver = {L"driver", 6}, device = {L"\xd55c\uae00", 2}, port = {L"PORT:", 5};
    const size_t expected = sizeof(DEVNAMES) + (7 + 3 + 6) * sizeof(WCHAR);
    clear(backing, sizeof(backing));
    raw[0] = 0xff;
    if (print_write_devnames(NULL, 0, driver, device, port, TRUE) != expected ||
        print_write_devnames(raw, expected - 1, driver, device, port, TRUE) != expected ||
        raw[0] != 0xff) return 1;

    if (print_write_devnames(raw, expected, driver, device, port, TRUE) != expected ||
        !print_read_devnames(raw, expected, &view) || view.flags != DN_DEFAULTPRN ||
        view.driver.offset != 4 || view.driver.length != 6 ||
        view.device.offset != 11 || view.device.length != 2 ||
        view.output.offset != 14 || view.output.length != 5 ||
        raw[22] != 0x5c || raw[23] != 0xd5 || raw[24] != 0x00 || raw[25] != 0xae) return 2;
    if (print_read_devnames(raw, expected - 1, &view) ||
        print_read_devnames(raw, sizeof(DEVNAMES) - 1, &view) ||
        view.flags != DN_DEFAULTPRN || view.device.length != 2) return 3;
    raw[offsetof(DEVNAMES, wDeviceOffset)] = 1;
    if (print_read_devnames(raw, expected, &view)) return 4;
    raw[offsetof(DEVNAMES, wDeviceOffset)] = 0xff;
    if (print_read_devnames(raw, expected, &view)) return 5;
    if (print_write_devnames(raw, sizeof(backing) - 1, (struct print_name){L"n", SIZE_MAX},
                             device, port, FALSE) ||
        print_write_devnames(raw, sizeof(backing) - 1, (struct print_name){L"a\0b", 3},
                             device, port, FALSE)) return 6;
    if (print_write_devnames(raw, expected, driver, device, port, FALSE) != expected ||
        !print_read_devnames(raw, expected, &view) || view.flags) return 7;
    return 0;
}

void start(void)
{
    int result = devmode_and_page();
    if (result) ExitProcess(10 + result);
    result = devnames();
    if (result) ExitProcess(20 + result);
    ExitProcess(42);
}
