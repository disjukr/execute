static UINT dialog_command, dialog_dispatch;
static BOOL dialog_want_key;

static LRESULT CALLBACK dialog_probe_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_GETDLGCODE) return dialog_want_key ? DLGC_WANTMESSAGE : 0;
    if (message == DM_GETDEFID) return MAKELRESULT(7, DC_HASDEFID);
    if (message == WM_COMMAND) {
        if (lparam) ExitProcess(203);
        dialog_command = LOWORD(wparam);
    }
    if (message == WM_APP + 17 || message == WM_KEYDOWN) dialog_dispatch++;
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

static void check_dialog_message_routing(void)
{
    HMODULE user = GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *route)(HWND, LPMSG) = (void *)required(user, "IsDialogMessageW");
    static const WCHAR name[] = L"Execute Dialog Message Probe";
    WNDCLASSW cls = {.lpfnWndProc = dialog_probe_proc, .lpszClassName = name};
    ATOM atom = RegisterClassW(&cls);
    HWND first = CreateWindowExW(0, MAKEINTRESOURCEW(atom), name, 0, 0, 0, 32, 32,
        NULL, NULL, NULL, NULL);
    HWND other = CreateWindowExW(0, MAKEINTRESOURCEW(atom), name, 0, 0, 0, 32, 32,
        NULL, NULL, NULL, NULL);
    MSG msg = {.hwnd = first, .message = WM_KEYDOWN, .wParam = VK_ESCAPE};
    if (!atom || !first || !other || route(NULL, &msg) || route(first, NULL) ||
        route(other, &msg) || dialog_command) ExitProcess(204);
    if (!route(first, &msg) || dialog_command != IDCANCEL || dialog_dispatch) ExitProcess(205);
    msg.wParam = VK_RETURN;
    if (!route(first, &msg) || dialog_command != 7 || dialog_dispatch) ExitProcess(206);
    msg.wParam = VK_TAB;
    if (route(first, &msg)) ExitProcess(207);
    dialog_want_key = TRUE;
    msg.wParam = VK_RETURN;
    if (!route(first, &msg) || dialog_command != 7 || dialog_dispatch != 1) ExitProcess(208);
    msg.message = WM_APP + 17;
    if (!route(first, &msg) || dialog_dispatch != 2 || !DestroyWindow(first) ||
        !DestroyWindow(other)) ExitProcess(209);
}
