#include <winspool.h>

static UINT start_doc_callbacks;
static BOOL CALLBACK record_start_doc(HDC dc, INT status)
{
    if (!dc || status) ExitProcess(170);
    ++start_doc_callbacks;
    return FALSE;
}

static void check_print_no_device(void)
{
    HMODULE spooler = LoadLibraryW(L"winspool.drv");
    if (!spooler) ExitProcess(171);
    BOOL (WINAPI *open)(LPWSTR, LPHANDLE, LPPRINTER_DEFAULTSW) = (void *)required(spooler, "OpenPrinterW");
    BOOL (WINAPI *close)(HANDLE) = (void *)required(spooler, "ClosePrinter");
    BOOL (WINAPI *driver)(HANDLE, LPWSTR, DWORD, LPBYTE, DWORD, LPDWORD) =
        (void *)required(spooler, "GetPrinterDriverW");
    BOOL (WINAPI *get_default)(LPWSTR, LPDWORD) = (void *)required(spooler, "GetDefaultPrinterW");
    HANDLE printer = INVALID_HANDLE_VALUE;
    if (open(L"No configured guest printer", &printer, NULL) || printer ||
        GetLastError() != ERROR_INVALID_PRINTER_NAME)
        ExitProcess(172);
    if (close(printer) || GetLastError() != ERROR_INVALID_HANDLE ||
        driver(printer, NULL, 1, NULL, 0, NULL) || GetLastError() != ERROR_INVALID_HANDLE)
        ExitProcess(173);

    HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
    HDC (WINAPI *create)(LPCWSTR,LPCWSTR,LPCWSTR,const DEVMODEW *) = (void *)required(gdi, "CreateDCW");
    HDC (WINAPI *memory_dc)(HDC) = (void *)required(gdi, "CreateCompatibleDC");
    BOOL (WINAPI *delete_dc)(HDC) = (void *)required(gdi, "DeleteDC");
    INT (WINAPI *set_abort)(HDC, ABORTPROC) = (void *)required(gdi, "SetAbortProc");
    INT (WINAPI *start)(HDC, const DOCINFOW *) = (void *)required(gdi, "StartDocW");
    INT (WINAPI *abort_doc)(HDC) = (void *)required(gdi, "AbortDoc");
    INT (WINAPI *end_doc)(HDC) = (void *)required(gdi, "EndDoc");
    INT (WINAPI *start_page)(HDC) = (void *)required(gdi, "StartPage");
    INT (WINAPI *end_page)(HDC) = (void *)required(gdi, "EndPage");
    if (create(L"WINSPOOL", L"No configured guest printer", NULL, NULL) ||
        GetLastError() != ERROR_INVALID_PRINTER_NAME)
        ExitProcess(174);
    HDC memory = memory_dc(NULL);
    if (!memory || start(NULL, NULL) != SP_ERROR || abort_doc(NULL) != SP_ERROR ||
        start_page(NULL) != SP_ERROR || end_page(NULL) != SP_ERROR || end_doc(NULL) != SP_ERROR ||
        !set_abort(memory, record_start_doc) || start(memory, NULL) || start_doc_callbacks != 1 ||
        !set_abort(memory, NULL) || start(memory, NULL) || abort_doc(memory) ||
        start_page(memory) != 1 || end_page(memory) || end_doc(memory) || !delete_dc(memory))
        ExitProcess(175);

    DWORD chars = 0;
    if (get_default(NULL, &chars)) ExitProcess(176);
    if (GetLastError() == ERROR_FILE_NOT_FOUND) return;
    WCHAR queue[CCHDEVICENAME];
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || !chars || chars > CCHDEVICENAME ||
        !get_default(queue, &chars) || !open(queue, &printer, NULL) || !close(printer))
        ExitProcess(177);
    HDC printer_dc = create(L"WINSPOOL", queue, NULL, NULL);
    INT (WINAPI *caps)(HDC, INT) = (void *)required(gdi, "GetDeviceCaps");
    BOOL (WINAPI *paint)(HDC, INT, INT, INT, INT, DWORD) = (void *)required(gdi, "PatBlt");
    DOCINFOW info = {sizeof(info), L"Print bridge probe"};
    if (!printer_dc || caps(printer_dc, TECHNOLOGY) != DT_RASPRINTER ||
        caps(printer_dc, HORZRES) != 8 || caps(printer_dc, VERTRES) != 8 ||
        start(printer_dc, &info) <= 0 || start_page(printer_dc) <= 0 ||
        !paint(printer_dc, 0, 0, 2, 2, BLACKNESS) ||
        end_page(printer_dc) <= 0 || end_doc(printer_dc) <= 0)
        ExitProcess(178);
    if (start(printer_dc, &info) <= 0 || start_page(printer_dc) <= 0 ||
        abort_doc(printer_dc) <= 0 || !delete_dc(printer_dc))
        ExitProcess(179);
}
