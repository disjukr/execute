/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Measured class properties. GetThemeColor exposes hints, not the sampled
 * border and fill of an image-based background. See windows-theme.js. */
#include "windows-theme.inc"

static unsigned push_index(int state)
{
    return state==PBS_DEFAULTED_ANIMATING ? PBS_DEFAULTED-1 :
           state>=PBS_NORMAL && state<=PBS_DEFAULTED ? state-1 : 0;
}

static HRESULT button_part(HTHEME theme,int part,HRESULT missing)
{
    UINT id;
    HRESULT hr=theme_class_id(theme,&id);
    if (FAILED(hr)) return hr;
    if (id!=THEME_BUTTON) return E_PROP_ID_UNSUPPORTED;
    return part==BP_PUSHBUTTON ? S_OK : missing;
}

BOOL WINAPI IsThemePartDefined(HTHEME theme,int part,int state)
{
    /* Definition tests for state-specific property overrides. Hot and
     * pressed inherit the part's image strip and still draw successfully. */
    return SUCCEEDED(button_part(theme,part,E_FAIL)) &&
           (!state || state==PBS_DISABLED || state==PBS_DEFAULTED);
}

BOOL WINAPI IsThemeBackgroundPartiallyTransparent(HTHEME theme,int part,int state)
{
    return SUCCEEDED(button_part(theme,part,E_FAIL));
}

static HRESULT theme_rect(HTHEME theme,int part,const RECT *in,RECT *out,BOOL extent)
{
    HRESULT hr=button_part(theme,part,part ? E_FAIL : S_OK);
    if (FAILED(hr)) return hr;
    if (!in || !out) return E_POINTER;
    int inset=part ? push_inset : 1;
    *out=*in;
    InflateRect(out,extent ? inset : -inset,extent ? inset : -inset);
    return S_OK;
}

HRESULT WINAPI GetThemeBackgroundContentRect(HTHEME theme,HDC dc,int part,int state,
                                             const RECT *bounds,RECT *content)
{
    return theme_rect(theme,part,bounds,content,FALSE);
}

HRESULT WINAPI GetThemeBackgroundExtent(HTHEME theme,HDC dc,int part,int state,
                                        const RECT *content,RECT *bounds)
{
    return theme_rect(theme,part,content,bounds,TRUE);
}

HRESULT WINAPI GetThemePartSize(HTHEME theme,HDC dc,int part,int state,RECT *bounds,
                                enum THEMESIZE mode,SIZE *size)
{
    HRESULT hr=button_part(theme,part,part ? E_FAIL : S_OK);
    if (FAILED(hr)) return hr;
    if (!size) return E_POINTER;
    switch (mode) {
    case TS_MIN: *size=part ? push_minimum : (SIZE){2,2}; break;
    case TS_TRUE: *size=part ? push_natural : (SIZE){3,3}; break;
    case TS_DRAW:
        if (!part) return E_INVALIDARG;
        *size=bounds ? (SIZE){bounds->right-bounds->left,bounds->bottom-bounds->top} : (SIZE){0};
        break;
    default: return E_INVALIDARG;
    }
    return S_OK;
}

HRESULT WINAPI GetThemeMargins(HTHEME theme,HDC dc,int part,int state,int property,RECT *bounds,MARGINS *out)
{
    HRESULT hr=button_part(theme,part,E_PROP_ID_UNSUPPORTED);
    if (FAILED(hr)) return hr;
    if (!out) return E_POINTER;
    switch (property) {
    case TMT_SIZINGMARGINS:
        *out=(MARGINS){push_sizing.cx,push_sizing.cx,push_sizing.cy,push_sizing.cy};
        return S_OK;
    case TMT_CONTENTMARGINS:
        *out=(MARGINS){push_inset,push_inset,push_inset,push_inset};
        return S_OK;
    default: return E_PROP_ID_UNSUPPORTED;
    }
}

HRESULT WINAPI GetThemeColor(HTHEME theme,int part,int state,int property,COLORREF *out)
{
    HRESULT hr=button_part(theme,part,E_PROP_ID_UNSUPPORTED);
    if (FAILED(hr)) return hr;
    if (!out) return E_POINTER;
    switch (property) {
    case TMT_TEXTCOLOR: *out=push_text[push_index(state)]; return S_OK;
    case TMT_FILLCOLORHINT: *out=push_fill_hint; return S_OK;
    case TMT_BORDERCOLORHINT: *out=push_border_hint; return S_OK;
    default: return E_PROP_ID_UNSUPPORTED;
    }
}

HRESULT WINAPI GetThemeInt(HTHEME theme,int part,int state,int property,int *out)
{
    HRESULT hr=button_part(theme,part,E_PROP_ID_UNSUPPORTED);
    if (FAILED(hr)) return hr;
    if (!out) return E_POINTER;
    if (property!=TMT_IMAGECOUNT) return E_PROP_ID_UNSUPPORTED;
    *out=ARRAYSIZE(push_transitions);
    return S_OK;
}

HRESULT WINAPI GetThemeEnumValue(HTHEME theme,int part,int state,int property,int *out)
{
    HRESULT hr=button_part(theme,part,E_PROP_ID_UNSUPPORTED);
    if (FAILED(hr)) return hr;
    if (!out) return E_POINTER;
    if (property==TMT_BGTYPE) *out=BT_IMAGEFILE;
    else if (property==TMT_SIZINGTYPE) *out=ST_STRETCH;
    else return E_PROP_ID_UNSUPPORTED;
    return S_OK;
}

HRESULT WINAPI GetThemePropertyOrigin(HTHEME theme,int part,int state,int property,enum PROPERTYORIGIN *out)
{
    UINT id;
    HRESULT hr=theme_class_id(theme,&id);
    if (FAILED(hr)) return hr;
    if (!out) return E_POINTER;
    *out=PO_NOTFOUND;
    if (id!=THEME_BUTTON || part!=BP_PUSHBUTTON) return S_OK;
    switch (property) {
    case TMT_TEXTCOLOR: *out=state==PBS_DISABLED ? PO_STATE : PO_PART; break;
    case TMT_SIZINGMARGINS: case TMT_CONTENTMARGINS: case TMT_FILLCOLORHINT: case TMT_BORDERCOLORHINT:
    case TMT_IMAGECOUNT: case TMT_BGTYPE: case TMT_SIZINGTYPE: case TMT_TRANSITIONDURATIONS:
        *out=PO_PART;
        break;
    }
    return S_OK;
}

HRESULT WINAPI GetThemeFont(HTHEME theme,HDC dc,int part,int state,int property,LOGFONTW *font)
{
    /* The control uses the selected HFONT, not a TMT_FONT override. */
    UINT id;
    HRESULT hr=theme_class_id(theme,&id);
    return FAILED(hr) ? hr : E_PROP_ID_UNSUPPORTED;
}

HRESULT WINAPI GetThemeTransitionDuration(HTHEME theme,int part,int from,int to,int property,DWORD *duration)
{
    if (!duration || from<1 || to<1) return E_INVALIDARG;
    HRESULT hr=button_part(theme,part,E_PROP_ID_UNSUPPORTED);
    if (hr==E_HANDLE) return hr;
    *duration=0;
    if (FAILED(hr) || property!=TMT_TRANSITIONDURATIONS) return E_PROP_ID_UNSUPPORTED;
    if (from>ARRAYSIZE(push_transitions) || to>ARRAYSIZE(push_transitions[0])) return E_INVALIDARG;
    *duration=push_transitions[from-1][to-1];
    return S_OK;
}
