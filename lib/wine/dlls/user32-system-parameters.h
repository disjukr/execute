/* Wine win32u/sysparams.c default twip values and supported DPI queries.
 * Use the compact desktop's GUI font and menu/caption geometry. */
#ifdef _WIN64
__declspec(dllimport) void WINAPI copy_system_parameter(void *, const void *, SIZE_T) __asm__("RtlCopyMemory");
static int GuestSystemFont(LOGFONTW *font)
{
    int size=GetObjectW(GetStockObject(DEFAULT_GUI_FONT),sizeof(*font),font);
    if (size==sizeof(*font)) font->lfCharSet=DEFAULT_CHARSET;
    return size;
}
#else
int GuestSystemFont(LOGFONTW *);
static void copy_system_parameter(BYTE *dest, const BYTE *source, SIZE_T n)
{
    while (n--) *dest++=*source++;
}
#endif

BOOL WINAPI SystemParametersInfoForDpi(UINT action, UINT val, void *out, UINT flags, UINT dpi)
{
    (void)val;
    (void)flags;
    if (!out || dpi>INT_MAX || (action!=SPI_GETICONTITLELOGFONT &&
        action!=SPI_GETICONMETRICS && action!=SPI_GETNONCLIENTMETRICS)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!dpi) dpi=GetDpiForSystem();
    LOGFONTW font;
    if (GuestSystemFont(&font)!=sizeof(font)) return FALSE;
    font.lfHeight=MulDiv(font.lfHeight,dpi,GUEST_DESKTOP_DPI);
    font.lfWidth=MulDiv(font.lfWidth,dpi,GUEST_DESKTOP_DPI);

    if (action==SPI_GETICONTITLELOGFONT) {
        *(LOGFONTW *)out=font;
        return TRUE;
    }
    if (action==SPI_GETICONMETRICS) {
        ICONMETRICSW *icon=out;
        if (icon->cbSize!=sizeof(*icon)) return FALSE;
        const INT spacing=MulDiv(1125,dpi,1440);
        *icon=(ICONMETRICSW){sizeof(*icon),spacing,spacing,TRUE,font};
        return TRUE;
    }

    NONCLIENTMETRICSW *metrics=out;
    const UINT legacy_size=FIELD_OFFSET(NONCLIENTMETRICSW,iPaddedBorderWidth);
    const UINT size=metrics->cbSize;
    if (size!=sizeof(*metrics) && size!=legacy_size) return FALSE;
    const INT font_height=font.lfHeight<0 ? -font.lfHeight : font.lfHeight;
    const INT control_height=2+font_height;
    NONCLIENTMETRICSW value={
        .cbSize=size,
        .iBorderWidth=max(1,MulDiv(15,dpi,1440)),
        .iScrollWidth=max(8,MulDiv(240,dpi,1440)),
        .iScrollHeight=max(8,MulDiv(240,dpi,1440)),
        .iCaptionWidth=max(8,MulDiv(270,dpi,1440)),
        .iCaptionHeight=max(control_height,GetSystemMetricsForDpi(SM_CYCAPTION,dpi)-1),
        .iPaddedBorderWidth=GetSystemMetricsForDpi(SM_CXPADDEDBORDER,dpi),
        .lfCaptionFont=font,
        .iSmCaptionWidth=MulDiv(225,dpi,1440),
        .iSmCaptionHeight=max(control_height,MulDiv(225,dpi,1440)),
        .lfSmCaptionFont=font,
        .iMenuWidth=MulDiv(270,dpi,1440),
        .iMenuHeight=max(control_height,GetSystemMetricsForDpi(SM_CYMENU,dpi)),
        .lfMenuFont=font,
        .lfStatusFont=font,
        .lfMessageFont=font,
    };
    value.lfCaptionFont.lfWeight=FW_BOLD;
    copy_system_parameter((BYTE *)metrics,(const BYTE *)&value,size);
    return TRUE;
}

/* Wine's per-DPI metrics also back these unscaled queries. The work area
 * reflects the browser desktop, and the bell uses Wine's enabled default. */
BOOL WINAPI SystemParametersInfoW(UINT action, UINT val, void *out, UINT flags)
{
    switch (action) {
#include "wine-user32-preferences.inc"
    case SPI_GETANIMATION: {
        ANIMATIONINFO *info=out;
        if (!info || info->cbSize!=sizeof(*info)) break;
        info->iMinAnimate=FALSE;
        return TRUE;
    }
    case SPI_GETMOUSE: {
        /* Wine's MouseThreshold1, MouseThreshold2 and MouseSpeed. */
        int *values=out;
        if (!values) break;
        values[0]=6;
        values[1]=10;
        values[2]=1;
        return TRUE;
    }
    case SPI_GETHIGHCONTRAST: {
        /* Wine win32u/sysparams.c exposes a desktop without a contrast scheme. */
        HIGHCONTRASTW *contrast=out;
        if (!contrast || contrast->cbSize!=sizeof(*contrast)) break;
        contrast->dwFlags=0;
        contrast->lpszDefaultScheme=NULL;
        return TRUE;
    }
    case SPI_GETICONTITLELOGFONT:
    case SPI_GETICONMETRICS:
    case SPI_GETNONCLIENTMETRICS:
        return SystemParametersInfoForDpi(action,val,out,flags,GetDpiForSystem());
    /* Wine win32u/sysparams.c defaults for the compact grayscale desktop. */
    case SPI_GETBEEP:
    case SPI_GETFONTSMOOTHING:
        if (!out) break;
        *(BOOL *)out=TRUE;
        return TRUE;
    case SPI_GETFONTSMOOTHINGTYPE:
        if (!out) break;
        *(UINT *)out=FE_FONTSMOOTHINGSTANDARD;
        return TRUE;
    case SPI_GETMENUDROPALIGNMENT: /* Wine's left-aligned desktop default */
    case SPI_GETFONTSMOOTHINGCONTRAST:
        if (!out) break;
        *(UINT *)out=0;
        return TRUE;
    case SPI_GETFONTSMOOTHINGORIENTATION:
        if (!out) break;
        *(UINT *)out=FE_FONTSMOOTHINGORIENTATIONRGB;
        return TRUE;
    case SPI_GETWORKAREA: {
        if (!out) break;
        MONITORINFO monitor={.cbSize=sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromPoint((POINT){0,0},MONITOR_DEFAULTTOPRIMARY),&monitor)) return FALSE;
        *(RECT *)out=monitor.rcWork;
        return TRUE;
    }
    default:
        SetLastError(ERROR_INVALID_SPI_VALUE);
        return FALSE;
    }
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}
