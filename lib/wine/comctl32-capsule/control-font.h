#ifndef EXECUTE_CONTROL_FONT_H
#define EXECUTE_CONTROL_FONT_H

struct control_font { HFONT font,default_font; HANDLE registration; };

/* The stock System font is only a logical descriptor in compact GDI. Use
 * the same embedded face as the edit control when no usable font was set. */
static HGDIOBJ select_control_font(HDC dc, struct control_font *state)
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

static void release_control_font(struct control_font *state)
{
    if (state->default_font) DeleteObject(state->default_font);
    if (state->registration) RemoveFontMemResourceEx(state->registration);
}
#endif
