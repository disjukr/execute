#include "printer-profile.h"

__declspec(dllimport) DWORD WINAPI TestBindPdfProfile(uint64_t, const struct print_printer_profile *);
__declspec(dllimport) void WINAPI TestUnbindPdfProfile(void);

static struct print_printer_profile profile = {
    .device_id = 18,
    .name = L"Execute PDF \ud55c\uae00",
    .width_tenth_mm = 2159,
    .length_tenth_mm = 2794,
    .left_tenth_mm = 127,
    .top_tenth_mm = 127,
    .right_tenth_mm = 127,
    .bottom_tenth_mm = 127,
    .x_dpi = 300,
    .y_dpi = 300,
};

static void check(BOOL condition, UINT code)
{
    if (!condition) ExitProcess(code);
}

static BOOL equal(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

void start(void)
{
    HANDLE printer = INVALID_HANDLE_VALUE, other = NULL;
    DWORD needed = 0;
    _Alignas(PRINTER_INFO_4W) BYTE storage[256];
    volatile BYTE *sentinel = storage;
    PRINTER_DEFAULTSW denied = {.DesiredAccess = PRINTER_ACCESS_ADMINISTER};
    PRINTER_DEFAULTSW allowed = {.DesiredAccess = PRINTER_ACCESS_USE};

    check(!OpenPrinterW(profile.name, &printer, NULL) &&
          GetLastError() == ERROR_INVALID_PRINTER_NAME && printer == INVALID_HANDLE_VALUE, 10);
    check(TestBindPdfProfile(1, &profile) == ERROR_SUCCESS, 11);
    check(!OpenPrinterW(NULL, &printer, NULL) && GetLastError() == ERROR_INVALID_PRINTER_NAME, 12);
    check(!OpenPrinterW(L"\\\\server\\Execute PDF", &printer, NULL) &&
          GetLastError() == ERROR_INVALID_PRINTER_NAME, 13);
    check(!OpenPrinterW(profile.name, &printer, &denied) && GetLastError() == ERROR_ACCESS_DENIED &&
          printer == INVALID_HANDLE_VALUE, 14);
    check(OpenPrinterW(L"execute pdf \ud55c\uae00", &printer, NULL) &&
          OpenPrinterW(profile.name, &other, &allowed) && printer && other && printer != other, 15);
    check(!GetPrinterDriverW(printer, NULL, 1, NULL, 0, &needed) &&
          GetLastError() == ERROR_INSUFFICIENT_BUFFER &&
          needed == sizeof(DRIVER_INFO_1W) + sizeof(L"Execute raster PDF"), 20);
    sentinel[0] = 0xa5;
    check(!GetPrinterDriverW(printer, NULL, 1, storage, needed - 1, &needed) &&
          GetLastError() == ERROR_INSUFFICIENT_BUFFER && sentinel[0] == 0xa5, 21);
    check(GetPrinterDriverW(printer, NULL, 1, storage, needed, &needed), 22);
    DRIVER_INFO_1W *driver = (DRIVER_INFO_1W *)storage;
    check(driver->pName == (WCHAR *)(driver + 1) && equal(driver->pName, L"Execute raster PDF"), 23);
    check(GetPrinterDriverW(printer, L"windows X64", 1, storage, needed, &needed), 24);
    check(!GetPrinterDriverW(printer, L"Windows NT x86", 1, storage, sizeof(storage), &needed) &&
          GetLastError() == ERROR_INVALID_ENVIRONMENT, 25);
    check(!GetPrinterDriverW(printer, NULL, 2, storage, sizeof(storage), &needed) &&
          GetLastError() == ERROR_INVALID_LEVEL, 26);
    check(!GetPrinterW(other, 4, NULL, 0, &needed) && GetLastError() == ERROR_INSUFFICIENT_BUFFER &&
          GetPrinterW(other, 4, storage, needed, &needed), 30);
    PRINTER_INFO_4W *info = (PRINTER_INFO_4W *)storage;
    check(info->pPrinterName == (WCHAR *)(info + 1) && equal(info->pPrinterName, profile.name) &&
          !info->pServerName && info->Attributes == PRINTER_ATTRIBUTE_LOCAL, 31);

    check(ClosePrinter(printer) && !ClosePrinter(printer) && GetLastError() == ERROR_INVALID_HANDLE, 40);
    check(!GetPrinterDriverW(printer, NULL, 1, NULL, 0, &needed) && GetLastError() == ERROR_INVALID_HANDLE, 41);
    TestUnbindPdfProfile();
    check(!ClosePrinter(other) && GetLastError() == ERROR_INVALID_HANDLE, 43);
    check(!OpenPrinterW(profile.name, &printer, NULL) && GetLastError() == ERROR_INVALID_PRINTER_NAME, 44);
    check(TestBindPdfProfile(1, &profile) == ERROR_INVALID_PARAMETER &&
          TestBindPdfProfile(2, &profile) == ERROR_SUCCESS &&
          OpenPrinterW(profile.name, &printer, NULL) && printer != other && ClosePrinter(printer), 45);
    TestUnbindPdfProfile();
    ExitProcess(42);
}
