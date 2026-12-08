/* Private test-only ownership object. Not an HWND, PropertySheetW, or native
 * ownership policy. Owned page handles come from the same COMCTL module. */
struct sheet_admission_snapshot {
    HWND owner;
    HINSTANCE instance;
    DWORD flags;
    UINT icon,count;
    HPROPSHEETPAGE page;
    WCHAR caption[129];
};
UINT_PTR WINAPI ExecuteReserveSheetPages(const PROPSHEETHEADERW *);
BOOL WINAPI ExecuteReadSheetReservation(UINT_PTR,UINT,struct sheet_admission_snapshot *);
BOOL WINAPI ExecuteAdoptReservedSheetPages(UINT_PTR);
/* Reserved: return all pages to caller. Adopted: remove all and release in
 * reverse order. This closes only the typed reservation, not a UI window. */
BOOL WINAPI ExecuteCloseSheetReservation(UINT_PTR);
