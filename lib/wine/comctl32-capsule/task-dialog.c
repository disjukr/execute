/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Use Wine's task-dialog command IDs and resource-string convention.
 * Interactive callbacks and dynamic TDM messages require a USER window. */
#include <windows.h>
#include <commctrl.h>

__declspec(dllimport) INT WINAPI ExecuteTaskDialogPanel(HWND, const void *);

struct task_button {
    LPCWSTR label;
    INT id;
};

struct task_panel {
    LPCWSTR title, instruction, content;
    const struct task_button *buttons;
    UINT count, default_index, cancel_id, icon;
    UINT width, flags;
    LPCWSTR verification;
};

/* String-table entries are counted, not necessarily NUL terminated. Only
 * allocate copies for IDs, and keep them alive across the modal request. */
static HRESULT resolve_text(HINSTANCE instance, LPCWSTR *text, WCHAR **copy)
{
    if (!*text || !IS_INTRESOURCE(*text)) return S_OK;
    LPCWSTR data = NULL;
    int len = LoadStringW(instance, LOWORD((UINT_PTR)*text), (LPWSTR)&data, 0);
    if (!data) return HRESULT_FROM_WIN32(ERROR_RESOURCE_NAME_NOT_FOUND);
    WCHAR *value = HeapAlloc(GetProcessHeap(), 0, (len + 1) * sizeof(WCHAR));
    if (!value) return E_OUTOFMEMORY;
    for (int i = 0; i < len; ++i) value[i] = data[i];
    value[len] = 0;
    *copy = value;
    *text = value;
    return S_OK;
}

HRESULT WINAPI execute_TaskDialogIndirect(const TASKDIALOGCONFIG *config, int *button,
                                           int *radio_button, BOOL *verification)
{
    static const struct task_button common[] = {
        {L"OK", IDOK}, {L"Yes", IDYES}, {L"No", IDNO},
        {L"Cancel", IDCANCEL}, {L"Retry", IDRETRY}, {L"Close", IDCLOSE}
    };
    if (!config || config->cbSize != sizeof(*config)) return E_INVALIDARG;
    if (config->dwFlags & ~(TDF_ALLOW_DIALOG_CANCELLATION | TDF_RTL_LAYOUT | TDF_SIZE_TO_CONTENT |
                            TDF_VERIFICATION_FLAG_CHECKED | TDF_POSITION_RELATIVE_TO_WINDOW) ||
        config->dwCommonButtons & ~0x3f || config->cRadioButtons ||
        config->pszExpandedInformation || config->pszFooter || config->pszFooterIcon ||
        config->pfCallback || config->cButtons > 12) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    if (config->cButtons && !config->pButtons) return E_INVALIDARG;

    struct task_button choices[18];
    struct task_panel panel = {
        .title = config->pszWindowTitle, .instruction = config->pszMainInstruction,
        .content = config->pszContent, .buttons = choices,
        .cancel_id = config->dwFlags & TDF_ALLOW_DIALOG_CANCELLATION ? IDCANCEL : 0,
        .width = config->cxWidth > 512 ? 512 : config->cxWidth,
        .flags = config->dwFlags, .verification = config->pszVerificationText
    };
    if (config->pszMainIcon == TD_WARNING_ICON) panel.icon = MB_ICONWARNING;
    else if (config->pszMainIcon == TD_ERROR_ICON) panel.icon = MB_ICONERROR;
    else if (config->pszMainIcon == TD_INFORMATION_ICON) panel.icon = MB_ICONINFORMATION;
    else if (config->pszMainIcon) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);

    for (UINT i = 0; i < config->cButtons; ++i) {
        const TASKDIALOG_BUTTON *custom = &config->pButtons[i];
        if (custom->nButtonID <= 0 || !custom->pszButtonText) return E_INVALIDARG;
        for (UINT j = 0; j < panel.count; ++j)
            if (choices[j].id == custom->nButtonID) return E_INVALIDARG;
        choices[panel.count++] = (struct task_button){custom->pszButtonText, custom->nButtonID};
    }
    UINT bits = config->dwCommonButtons;
    if (!bits && !panel.count) bits = TDCBF_OK_BUTTON;
    for (UINT i = 0; i < ARRAYSIZE(common); ++i) {
        if (!(bits & (1u << i))) continue;
        for (UINT j = 0; j < panel.count; ++j)
            if (choices[j].id == common[i].id) return E_INVALIDARG;
        choices[panel.count++] = common[i];
    }
    for (UINT i = 0; i < panel.count; ++i) {
        if (choices[i].id == config->nDefaultButton) panel.default_index = i;
        if (choices[i].id == IDCANCEL) panel.cancel_id = IDCANCEL;
    }

    LPCWSTR *texts[] = {&panel.title, &panel.instruction, &panel.content, &panel.verification};
    WCHAR *copies[ARRAYSIZE(texts) + 12] = {0};
    HRESULT hr = S_OK;
    for (UINT i = 0; i < ARRAYSIZE(texts) + config->cButtons; ++i) {
        LPCWSTR *text = i < ARRAYSIZE(texts) ? texts[i] : &choices[i - ARRAYSIZE(texts)].label;
        hr = resolve_text(config->hInstance, text, &copies[i]);
        if (FAILED(hr)) goto done;
    }
    /* Command IDs are positive INTs. The private panel response carries
     * the verification state in the remaining bit. */
    UINT result = ExecuteTaskDialogPanel(config->hwndParent, &panel);
    if (!result) {
        DWORD error = GetLastError();
        hr = error ? HRESULT_FROM_WIN32(error) : E_FAIL;
    } else {
        if (button) *button = result & INT_MAX;
        if (radio_button) *radio_button = 0;
        if (verification) *verification = !!(result & 0x80000000u);
    }
done:
    for (UINT i = 0; i < ARRAYSIZE(copies); ++i)
        if (copies[i]) HeapFree(GetProcessHeap(), 0, copies[i]);
    return hr;
}
