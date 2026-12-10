/* Wine win32u/sysparams.c default twip values and supported DPI queries.
 * Use the compact desktop's logical system font and menu/caption geometry. */
__declspec(dllimport) void WINAPI copy_system_parameter(void *, const void *, SIZE_T) __asm__("RtlCopyMemory");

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
    if (GetObjectW(GetStockObject(SYSTEM_FONT),sizeof(font),&font)!=sizeof(font)) return FALSE;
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
        .iCaptionHeight=max(control_height,GetSystemMetricsForDpi(SM_CYCAPTION,dpi)),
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
    copy_system_parameter(metrics,&value,size);
    return TRUE;
}
