/* Read the cancellation epoch between phases of expensive drawing work.
 * No bit is left set to cancel the *next* operation. A print job itself is
 * ended by EndDoc / AbortDoc, not by cancelling one operation on its DC. */
static LONG dc_cancel_epoch(DC *dc)
{
    if (dc->physDev==&dc->nulldrv) return 0;
    return ((browser_device *)dc->physDev)->cancel_epoch;
}

BOOL WINAPI CancelDC(HDC hdc)
{
    /* This may run on a different thread from the one holding the DC. */
    DC *dc=get_dc_obj(hdc);
    if (!dc) return FALSE;
    BOOL ok=!dc->attr->disabled;
    if (ok && dc->physDev!=&dc->nulldrv)
        InterlockedIncrement(&((browser_device *)dc->physDev)->cancel_epoch);
    GDI_ReleaseObj(hdc);
    return ok;
}

static BOOL device_escape_supported(INT code)
{
    return code==QUERYESCSUPPORT || code==GETPHYSPAGESIZE ||
           code==GETPRINTINGOFFSET || code==GETSCALINGFACTOR;
}

INT WINAPI ExtEscape(HDC hdc,INT code,INT in_size,const char *input,INT out_size,char *output)
{
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return 0;
    BOOL printer=as_printer_device(dc)!=NULL;
    release_dc_ptr(dc);
    /* The guest raster device doesn't pass through driver commands. */
    if (!printer || !device_escape_supported(code)) return 0;
    if (code==QUERYESCSUPPORT) {
        WORD query;
        if (!input || in_size<(INT)sizeof(query)) return 0;
        region_memcpy(&query,input,sizeof(query));
        return device_escape_supported(query);
    }
    if (!output || out_size<(INT)sizeof(POINT)) return 0;
    INT x=code==GETPHYSPAGESIZE ? PHYSICALWIDTH :
          code==GETPRINTINGOFFSET ? PHYSICALOFFSETX : SCALINGFACTORX;
    INT y=code==GETPHYSPAGESIZE ? PHYSICALHEIGHT :
          code==GETPRINTINGOFFSET ? PHYSICALOFFSETY : SCALINGFACTORY;
    POINT value={GetDeviceCaps(hdc,x),GetDeviceCaps(hdc,y)};
    region_memcpy(output,&value,sizeof(value));
    return 1;
}

BOOL WINAPI GetICMProfileW(HDC hdc,DWORD *size,WCHAR *filename)
{
    /* Wine's default virtual sRGB profile path (gdi32/icm.c). No host
     * color profile, registry key or file is exposed by this query. */
    static const WCHAR profile[]=L"c:\\windows\\system32\\spool\\drivers\\color\\sRGB Color Space Profile.icm";
    if (!size) return FALSE;
    DC *dc=get_dc_ptr(hdc);
    if (!dc) return FALSE;
    release_dc_ptr(dc);
    DWORD available=*size;
    *size=ARRAYSIZE(profile);
    if (available<ARRAYSIZE(profile)) {
        RtlSetLastWin32Error(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    if (filename) region_memcpy(filename,profile,sizeof(profile));
    return TRUE;
}
