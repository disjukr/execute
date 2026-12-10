#include <windows.h>
#include <commctrl.h>

struct status_window {
    UINT count;
    BOOL simple;
    BOOL positioning;
    INT parent_width, parent_height;
    HFONT font;
    INT edges[256];
    WCHAR *text[257];
    UINT type[257];
};

static const WCHAR state_property[] = L"ExecuteStatusWindow";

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
    if (SetWindowPos(window, NULL, 0, parent.bottom > 20 ? parent.bottom - 20 : 0,
                     parent.right, 20, SWP_NOACTIVATE | SWP_NOZORDER)) {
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
            HGDIOBJ old_font = state->font ? SelectObject(dc, state->font) : NULL;
            FillRect(dc, &client, GetSysColorBrush(COLOR_BTNFACE));
            INT left = 0;
            for (UINT i = 0; i < (state->simple ? 1 : state->count); ++i) {
                INT right = state->simple || state->edges[i] == -1 ? client.right : state->edges[i];
                UINT index = state->simple ? 256 : i;
                RECT bounds = {left + 3, client.top, right - 3, client.bottom};
                if (bounds.right > bounds.left && state->text[index])
                    DrawTextW(dc, state->text[index], -1, &bounds,
                              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
                left = right;
            }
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
    WNDCLASSW cls = {.lpfnWndProc = status_proc, .lpszClassName = STATUSCLASSNAMEW};
    return RegisterClassW(&cls) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

#include "create-status-window.inc"
