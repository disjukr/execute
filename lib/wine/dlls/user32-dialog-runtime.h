/* Message routing for an existing User32 window hierarchy. The key routing,
 * group traversal, and default-button update are from Wine user32/dialog.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */

static INT dialog_text_length(const WCHAR *text)
{
    INT length = 0;
    while (text[length]) length++;
    return length;
}

static BOOL has_guest_dialog(HWND);

static HWND dialog_message_target(HWND hwnd)
{
    while (GetWindowLongW(hwnd,GWL_STYLE)&DS_CONTROL) {
        HWND parent=GetParent(hwnd);
        if (!parent || !has_guest_dialog(parent)) break;
        hwnd=parent;
    }
    return hwnd;
}

struct dialog_control_query {
    INT id;
    HWND found;
};

static BOOL CALLBACK dialog_match_control(HWND child, LPARAM param)
{
    struct dialog_control_query *query = (void *)param;
    if (GetDlgCtrlID(child) != query->id) return TRUE;
    query->found = child;
    return FALSE;
}

static HWND dialog_find_control(HWND root, INT id)
{
    struct dialog_control_query query = {id, NULL};
    EnumChildWindows(root, dialog_match_control, (LPARAM)&query);
    return query.found;
}

struct dialog_mnemonic {
    HWND root, origin, found, wrap;
    UINT key;
    BOOL consider_current;
};

static BOOL CALLBACK dialog_find_mnemonic(HWND child, LPARAM param)
{
    struct dialog_mnemonic *query = (void *)param;
    if (child == query->origin) query->consider_current = TRUE;
    if (!IsWindowVisible(child) || !IsWindowEnabled(child)) return TRUE;
    LRESULT code = SendMessageW(child, WM_GETDLGCODE, 0, 0);
    if (!(code & (DLGC_BUTTON | DLGC_STATIC)) || !IsChild(query->root, child)) return TRUE;
    WCHAR text[128];
    if (!GetWindowTextW(child, text, ARRAYSIZE(text))) return TRUE;
    for (UINT i = 0; text[i] && text[i + 1]; i++) {
        if (text[i] != L'&') continue;
        if (text[i + 1] == L'&') { i++; continue; }
        if ((UINT_PTR)CharUpperW(MAKEINTRESOURCEW(text[i + 1])) != query->key) return TRUE;
        if (query->consider_current) {
            query->found = child;
            return FALSE;
        }
        if (!query->wrap) query->wrap = child;
        return TRUE;
    }
    return TRUE;
}

static BOOL dialog_accelerator(HWND origin, HWND dialog, WPARAM key)
{
    if (!key || key > 0xffff || !GetWindow(dialog, GW_CHILD)) return FALSE;
    struct dialog_mnemonic query = {
        .root = dialog, .origin = origin, .consider_current = origin == dialog,
        .key = (UINT_PTR)CharUpperW(MAKEINTRESOURCEW(key)),
    };
    EnumChildWindows(dialog, dialog_find_mnemonic, (LPARAM)&query);
    HWND child = query.found ? query.found : query.wrap;
    if (!child || !IsChild(dialog, child)) return FALSE;
    LRESULT code = SendMessageW(child, WM_GETDLGCODE, 0, 0);
    if (!IsChild(dialog, child)) return FALSE;
    if ((code & DLGC_STATIC) || (GetWindowLongW(child, GWL_STYLE) & BS_TYPEMASK) == BS_GROUPBOX) {
        SendMessageW(dialog, WM_NEXTDLGCTL, (WPARAM)child, 1);
        if (IsWindow(dialog)) SendMessageW(dialog, WM_NEXTDLGCTL, 0, 0);
    } else if (code & DLGC_BUTTON) SendMessageW(child, BM_CLICK, 0, 0);
    else return FALSE;
    return TRUE;
}

#include "wine-user32-dialog-message.inc"
