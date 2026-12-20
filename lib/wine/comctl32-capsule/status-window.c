#include <windows.h>
#include <commctrl.h>

enum { STATUS_HEIGHT = 22, STATUS_TOP = 2, STATUS_GAP = 2, STATUS_GRIP = 18 };

struct status_window {
    UINT count;
    BOOL simple;
    BOOL positioning;
    INT parent_width, parent_height;
    HFONT font;
    HFONT default_font;
    HANDLE registration;
    INT edges[256];
    WCHAR *text[257];
    UINT type[257];
};

static const WCHAR state_property[] = L"ExecuteStatusWindow";

/* The stock System font is only a logical descriptor in compact GDI. Use
 * the same embedded face as the edit control when no usable font was set. */
static HGDIOBJ select_status_font(HDC dc, struct status_window *state)
{
    if (state->font) {
        HGDIOBJ old = SelectObject(dc, state->font);
        if (old && old != HGDI_ERROR) {
            TEXTMETRICW metrics;
            if (GetTextMetricsW(dc, &metrics)) return old;
            SelectObject(dc, old);
        }
    }
    if (!state->default_font) {
        HMODULE user = GetModuleHandleW(L"user32.dll");
        HRSRC resource = FindResourceW(user, MAKEINTRESOURCEW(17201), MAKEINTRESOURCEW(10));
        DWORD installed = 0;
        if (resource && !state->registration)
            state->registration = AddFontMemResourceEx(LockResource(LoadResource(user, resource)),
                                                       SizeofResource(user, resource), NULL, &installed);
        LOGFONTW request = {.lfHeight = -12, .lfWeight = FW_NORMAL,
                            .lfCharSet = DEFAULT_CHARSET, .lfFaceName = L"Tahoma"};
        state->default_font = CreateFontIndirectW(&request);
    }
    return state->default_font ? SelectObject(dc, state->default_font) : NULL;
}

static BOOL part_rect(HWND window, struct status_window *state, UINT index, RECT *rect)
{
    if (!rect || (index >= state->count && index != 256) || !GetClientRect(window, rect)) return FALSE;
    rect->top = STATUS_TOP;
    if (index && index != 256) {
        INT previous = state->edges[index - 1];
        rect->left = previous < 0 || previous >= rect->right ? rect->right : previous + STATUS_GAP;
    }
    if (index != 256 && state->edges[index] != -1) rect->right = state->edges[index];
    else if (GetWindowLongPtrW(window, GWL_STYLE) & SBARS_SIZEGRIP) rect->right -= STATUS_GRIP;
    return TRUE;
}

static BOOL set_text(struct status_window *state, UINT part, UINT type, const WCHAR *text)
{
    WCHAR *copy = NULL;
    if (text) {
        SIZE_T length = 0;
        while (length < 65535 && text[length]) ++length;
        copy = HeapAlloc(GetProcessHeap(), 0, (length + 1) * sizeof(WCHAR));
        if (!copy) return FALSE;
        for (SIZE_T i = 0; i < length; ++i) copy[i] = text[i];
        copy[length] = 0;
    }
    if (state->text[part]) HeapFree(GetProcessHeap(), 0, state->text[part]);
    state->text[part] = copy;
    state->type[part] = type;
    return TRUE;
}

static INT text_length(const WCHAR *text)
{
    INT length = 0;
    if (text) while (text[length]) ++length;
    return length;
}

static void dock_status(HWND window, struct status_window *state)
{
    RECT parent;
    if (state->positioning || !GetClientRect(GetParent(window), &parent)) return;
    if (parent.right == state->parent_width && parent.bottom == state->parent_height) return;
    state->positioning = TRUE;
    if (SetWindowPos(window, NULL, 0, parent.bottom > STATUS_HEIGHT ? parent.bottom - STATUS_HEIGHT : 0,
                     parent.right, STATUS_HEIGHT, SWP_NOACTIVATE | SWP_NOZORDER)) {
        state->parent_width = parent.right;
        state->parent_height = parent.bottom;
    }
    state->positioning = FALSE;
}

static LRESULT CALLBACK status_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    struct status_window *state = GetPropW(window, state_property);
    if (message == WM_CREATE) {
        CREATESTRUCTW *create = (void *)lparam;
        state = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*state));
        if (!state) return -1;
        state->count = 1;
        state->edges[0] = -1;
        state->parent_width = create->cx;
        state->parent_height = create->y + create->cy;
        if (!SetPropW(window, state_property, state)) {
            HeapFree(GetProcessHeap(), 0, state);
            return -1;
        }
        if (!set_text(state, 0, 0, create->lpszName)) {
            RemovePropW(window, state_property);
            HeapFree(GetProcessHeap(), 0, state);
            return -1;
        }
        return 0;
    }
    if (!state) return DefWindowProcW(window, message, wparam, lparam);

    UINT part = LOBYTE(wparam) == SB_SIMPLEID ? 256 : LOBYTE(wparam);
    switch (message) {
    case WM_NCDESTROY:
        RemovePropW(window, state_property);
        if (state->default_font) DeleteObject(state->default_font);
        if (state->registration) RemoveFontMemResourceEx(state->registration);
        for (UINT i = 0; i <= 256; ++i) set_text(state, i, 0, NULL);
        HeapFree(GetProcessHeap(), 0, state);
        break;
    case WM_SIZE:
        dock_status(window, state);
        return 0;
    case WM_SETFONT:
        state->font = (HFONT)wparam;
        if (LOWORD(lparam)) InvalidateRect(window, NULL, FALSE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)state->font;
    case WM_SETTEXT:
        if (!set_text(state, 0, 0, (const WCHAR *)lparam)) return FALSE;
        InvalidateRect(window, NULL, FALSE);
        return TRUE;
    case WM_GETTEXT:
    case WM_GETTEXTLENGTH: {
        INT length = text_length(state->text[0]);
        if (message == WM_GETTEXTLENGTH) return length;
        if (!wparam || !lparam) return 0;
        if ((SIZE_T)length >= wparam) length = wparam - 1;
        WCHAR *text = (void *)lparam;
        for (INT i = 0; i < length; ++i) text[i] = state->text[0][i];
        text[length] = 0;
        return length;
    }
    case SB_SETTEXTW: {
        UINT type = wparam & 0xff00;
        if ((part >= state->count && part != 256) || (type & SBT_OWNERDRAW)) return FALSE;
        if (!set_text(state, part, type, (const WCHAR *)lparam)) return FALSE;
        InvalidateRect(window, NULL, FALSE);
        return TRUE;
    }
    case SB_GETTEXTW:
    case SB_GETTEXTLENGTHW: {
        if (part >= state->count && part != 256) return 0;
        INT length = text_length(state->text[part]);
        if (message == SB_GETTEXTW && lparam) {
            WCHAR *text = (void *)lparam;
            for (INT i = 0; i < length; ++i) text[i] = state->text[part][i];
            text[length] = 0;
        }
        return MAKELRESULT(length, state->type[part]);
    }
    case SB_GETBORDERS:
        if (!lparam) return FALSE;
        ((INT *)lparam)[0] = 0;
        ((INT *)lparam)[1] = STATUS_TOP;
        ((INT *)lparam)[2] = STATUS_GAP;
        return TRUE;
    case SB_GETRECT:
        return part_rect(window, state, part, (RECT *)lparam);
    case SB_SETPARTS:
        if (!wparam || wparam > 255 || !lparam) return FALSE;
        for (UINT i = wparam; i < state->count; ++i) set_text(state, i, 0, NULL);
        state->count = wparam;
        for (UINT i = 0; i < state->count; ++i) state->edges[i] = ((const INT *)lparam)[i];
        InvalidateRect(window, NULL, FALSE);
        return TRUE;
    case SB_GETPARTS:
        if (lparam) for (UINT i = 0; i < wparam && i < state->count; ++i)
            ((INT *)lparam)[i] = state->edges[i];
        return state->count;
    case SB_SIMPLE:
        state->simple = wparam != FALSE;
        InvalidateRect(window, NULL, FALSE);
        return TRUE;
    case SB_ISSIMPLE:
        return state->simple;
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(window, &paint);
        if (!dc) return 0;
        RECT client;
        if (GetClientRect(window, &client)) {
            HGDIOBJ old_font = select_status_font(dc, state);
            INT old_mode = SetBkMode(dc, TRANSPARENT);
            HBRUSH face = CreateSolidBrush(RGB(240,240,240));
            HBRUSH line = CreateSolidBrush(RGB(215,215,215));
            FillRect(dc, &client, face ? face : GetSysColorBrush(COLOR_BTNFACE));
            for (UINT i = 0; i < (state->simple ? 1 : state->count); ++i) {
                UINT index = state->simple ? 256 : i;
                RECT bounds;
                if (!part_rect(window, state, index, &bounds)) continue;
                if (line && i && bounds.left > 0 && bounds.left < client.right &&
                    !(state->type[index] & SBT_NOBORDERS)) {
                    RECT edge = {bounds.left - 1, bounds.top, bounds.left, bounds.bottom};
                    FillRect(dc, &edge, line);
                }
                if (bounds.right <= bounds.left || bounds.left >= client.right) continue;
                bounds.left += 3;
                bounds.right -= 3;
                if (bounds.right > bounds.left && state->text[index])
                    DrawTextW(dc, state->text[index], -1, &bounds,
                              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
            }
            if (line && (GetWindowLongPtrW(window, GWL_STYLE) & SBARS_SIZEGRIP)) {
                for (INT row = 0; row < 3; ++row) {
                    for (INT col = 0; col < 3 - row; ++col) {
                        INT x = client.right - 5 - col * 4, y = client.bottom - 5 - row * 4;
                        RECT dot = {x, y, x + 2, y + 2};
                        FillRect(dc, &dot, line);
                    }
                }
            }
            if (line) DeleteObject(line);
            if (face) DeleteObject(face);
            if (old_mode) SetBkMode(dc, old_mode);
            if (old_font && old_font != HGDI_ERROR) SelectObject(dc, old_font);
        }
        EndPaint(window, &paint);
        return 0;
    }
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

static BOOL register_status_class(void)
{
    WNDCLASSW cls = {.style = CS_GLOBALCLASS, .lpfnWndProc = status_proc,
                     .hInstance = GetModuleHandleW(L"comctl32.dll"), .lpszClassName = STATUSCLASSNAMEW};
    return RegisterClassW(&cls) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

/* Wine USER32 also asks for a class when an application creates its status
 * bar directly, without going through CreateStatusWindowW. */
BOOL register_tab_class(void);

BOOLEAN WINAPI RegisterClassNameW(LPCWSTR name)
{
    if (IS_INTRESOURCE(name)) return FALSE;
    if (CompareStringOrdinal(name, -1, STATUSCLASSNAMEW, -1, TRUE) == CSTR_EQUAL) return register_status_class();
    if (CompareStringOrdinal(name, -1, WC_TABCONTROLW, -1, TRUE) == CSTR_EQUAL) return register_tab_class();
    return FALSE;
}

#include "create-status-window.inc"
