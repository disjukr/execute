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
    BOOL (WINAPI *get)(HANDLE, DWORD, LPBYTE, DWORD, LPDWORD) = (void *)required(spooler, "GetPrinterW");
    LONG (WINAPI *properties)(HWND,HANDLE,LPWSTR,DEVMODEW *,DEVMODEW *,DWORD) =
        (void *)required(spooler,"DocumentPropertiesW");
    INT (WINAPI *device)(LPCWSTR,LPCWSTR,WORD,LPWSTR,const DEVMODEW *) =
        (void *)required(spooler,"DeviceCapabilitiesW");
    BOOL (WINAPI *enumerate)(DWORD, LPWSTR, DWORD, LPBYTE, DWORD, LPDWORD, LPDWORD) =
        (void *)required(spooler, "EnumPrintersW");
    if (GetProcAddress(spooler, (LPCSTR)203) != (FARPROC)get_default ||
        GetProcAddress(spooler, (LPCSTR)204)) ExitProcess(171);
    HANDLE printer = INVALID_HANDLE_VALUE;
    if (open(L"No configured guest printer", &printer, NULL) || printer ||
        GetLastError() != ERROR_INVALID_PRINTER_NAME ||
        device(L"No configured guest printer",NULL,DC_SIZE,NULL,NULL)!=-1 ||
        GetLastError()!=ERROR_INVALID_PRINTER_NAME ||
        properties(NULL,INVALID_HANDLE_VALUE,NULL,NULL,NULL,0)!=-1 || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(172);
    if (close(printer) || GetLastError() != ERROR_INVALID_HANDLE ||
        driver(printer, NULL, 1, NULL, 0, NULL) || GetLastError() != ERROR_INVALID_HANDLE ||
        get(printer, 4, NULL, 0, NULL) || GetLastError() != ERROR_INVALID_HANDLE)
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
    DWORD needed = 9, returned = 9;
    const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
    if (!enumerate(PRINTER_ENUM_CONNECTIONS, NULL, 4, NULL, 0, &needed, &returned) ||
        needed || returned || GetLastError() ||
        enumerate(PRINTER_ENUM_REMOTE, NULL, 4, NULL, 0, &needed, &returned) ||
        GetLastError() != ERROR_INVALID_FLAGS)
        ExitProcess(176);
    if (get_default(NULL, &chars)) ExitProcess(176);
    if (GetLastError() == ERROR_FILE_NOT_FOUND) {
        if (!enumerate(flags, NULL, 4, NULL, 0, &needed, &returned) ||
            needed || returned || GetLastError()) ExitProcess(176);
        return;
    }
    WCHAR queue[CCHDEVICENAME];
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || !chars || chars > CCHDEVICENAME ||
        !get_default(queue, &chars) || !open(queue, &printer, NULL))
        ExitProcess(177);
    union { PRINTER_INFO_4W data; BYTE bytes[sizeof(PRINTER_INFO_4W) + CCHDEVICENAME*sizeof(WCHAR)]; } item;
    if (enumerate(flags, NULL, 4, NULL, 0, &needed, &returned) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || returned ||
        needed != sizeof(PRINTER_INFO_4W) + chars*sizeof(WCHAR) ||
        !enumerate(flags, NULL, 4, item.bytes, needed, &needed, &returned) ||
        returned != 1 || !item.data.pPrinterName || item.data.pServerName ||
        item.data.Attributes != PRINTER_ATTRIBUTE_LOCAL)
        ExitProcess(177);
    for (DWORD i = 0; i < chars; ++i)
        if (item.data.pPrinterName[i] != queue[i]) ExitProcess(177);
    if (get(printer, 4, NULL, 0, &needed) || GetLastError() != ERROR_INSUFFICIENT_BUFFER ||
        needed != sizeof(PRINTER_INFO_4W) + chars*sizeof(WCHAR) ||
        !get(printer, 4, item.bytes, sizeof(item), &needed) ||
        !item.data.pPrinterName || item.data.pServerName || item.data.Attributes != PRINTER_ATTRIBUTE_LOCAL)
        ExitProcess(177);
    for (DWORD i = 0; i < chars; ++i)
        if (item.data.pPrinterName[i] != queue[i]) ExitProcess(177);
    DEVMODEW mode;
    LONG resolution[2];
    POINT paper;
    WORD id;
    WCHAR form[64];
    if (properties(NULL,printer,queue,NULL,NULL,0)!=sizeof(mode) ||
        properties(NULL,printer,queue,&mode,NULL,DM_OUT_BUFFER)!=IDOK ||
        mode.dmSize!=sizeof(mode) || mode.dmOrientation!=DMORIENT_PORTRAIT ||
        mode.dmPaperWidth!=12 || mode.dmPaperLength!=12 || mode.dmPrintQuality!=254 ||
        properties(NULL,printer,queue,&mode,&mode,DM_IN_BUFFER|DM_OUT_BUFFER)!=IDOK ||
        device(queue,NULL,DC_SIZE,NULL,NULL)!=sizeof(mode) ||
        device(queue,NULL,DC_FIELDS,NULL,NULL)!=mode.dmFields ||
        device(queue,NULL,DC_PAPERS,NULL,NULL)!=1 ||
        device(queue,NULL,DC_PAPERS,&id,NULL)!=1 || id!=DMPAPER_USER ||
        device(queue,NULL,DC_PAPERNAMES,form,NULL)!=1 || form[0]!='C' || form[6] ||
        device(queue,NULL,DC_PAPERSIZE,(WCHAR *)&paper,&mode)!=1 || paper.x!=12 || paper.y!=12 ||
        device(queue,NULL,DC_ENUMRESOLUTIONS,(WCHAR *)resolution,&mode)!=1 ||
        resolution[0]!=254 || resolution[1]!=254 || device(queue,NULL,DC_DUPLEX,NULL,NULL)!=0)
        ExitProcess(180);
    mode.dmOrientation=DMORIENT_LANDSCAPE;
    if (properties(NULL,printer,queue,&mode,&mode,DM_IN_BUFFER|DM_OUT_BUFFER)!=-1 ||
        GetLastError()!=ERROR_NOT_SUPPORTED || mode.dmOrientation!=DMORIENT_LANDSCAPE ||
        create(L"WINSPOOL",queue,NULL,&mode) || GetLastError()!=ERROR_NOT_SUPPORTED)
        ExitProcess(181);
    mode.dmOrientation=DMORIENT_PORTRAIT;
    if (!close(printer) || properties(NULL,printer,queue,NULL,NULL,0)!=-1 || GetLastError()!=ERROR_INVALID_HANDLE)
        ExitProcess(177);
    HDC printer_dc = create(L"WINSPOOL", queue, NULL, &mode);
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
