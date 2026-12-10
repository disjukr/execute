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
    UINT width, rtl;
};

static BOOL direct_text(const WCHAR *text)
{
    return !text || !IS_INTRESOURCE(text);
}

/* The compact runtime uses the same modal ownership path as MessageBoxW.
 * Keep Wine's standard command IDs and leave HWND callbacks and dynamic
 * control messages to a task dialog backed by real USER controls. */
HRESULT WINAPI execute_TaskDialogIndirect(const TASKDIALOGCONFIG *config, int *button,
                                           int *radio_button, BOOL *verification)
{
    static const struct task_button common[] = {
        {L"OK", IDOK}, {L"Yes", IDYES}, {L"No", IDNO},
        {L"Cancel", IDCANCEL}, {L"Retry", IDRETRY}, {L"Close", IDCLOSE}
    };
    if (!config || config->cbSize != sizeof(*config)) return E_INVALIDARG;
    if (config->dwFlags & ~(TDF_ALLOW_DIALOG_CANCELLATION | TDF_RTL_LAYOUT | TDF_SIZE_TO_CONTENT) ||
        config->dwCommonButtons & ~0x3f || config->cRadioButtons || config->pszVerificationText ||
        config->pszExpandedInformation || config->pszFooter || config->pszFooterIcon ||
        config->pfCallback || config->cButtons > 12 ||
        !direct_text(config->pszWindowTitle) || !direct_text(config->pszMainInstruction) ||
        !direct_text(config->pszContent)) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    if (config->cButtons && !config->pButtons) return E_INVALIDARG;

    struct task_button choices[18];
    struct task_panel panel = {
        .title = config->pszWindowTitle, .instruction = config->pszMainInstruction,
        .content = config->pszContent, .buttons = choices,
        .cancel_id = config->dwFlags & TDF_ALLOW_DIALOG_CANCELLATION ? IDCANCEL : 0,
        .width = config->cxWidth > 512 ? 512 : config->cxWidth,
        .rtl = !!(config->dwFlags & TDF_RTL_LAYOUT)
    };
    if (config->pszMainIcon == TD_WARNING_ICON) panel.icon = MB_ICONWARNING;
    else if (config->pszMainIcon == TD_ERROR_ICON) panel.icon = MB_ICONERROR;
    else if (config->pszMainIcon == TD_INFORMATION_ICON) panel.icon = MB_ICONINFORMATION;
    else if (config->pszMainIcon) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);

    for (UINT i = 0; i < config->cButtons; ++i) {
        const TASKDIALOG_BUTTON *custom = &config->pButtons[i];
        if (custom->nButtonID <= 0 || !custom->pszButtonText || !direct_text(custom->pszButtonText))
            return E_INVALIDARG;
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

    INT result = ExecuteTaskDialogPanel(config->hwndParent, &panel);
    if (!result) {
        DWORD error = GetLastError();
        return error ? HRESULT_FROM_WIN32(error) : E_FAIL;
    }
    if (button) *button = result;
    if (radio_button) *radio_button = 0;
    if (verification) *verification = FALSE;
    return S_OK;
}
