/* Headless common-dialog metadata. Argument order and no-default results
 * follow Wine comdlg32/printdlg.c. This optional capsule does not supply a
 * dialog UI, printer DC, output destination, or host spooler access. */
#include <windows.h>
#include <commdlg.h>
#include <cderr.h>
#include "../print/metadata.h"
#include "../print/printer-profile.h"

void WINAPI COMDLG32_SetCommDlgExtendedError(DWORD error);

static CRITICAL_SECTION profile_lock={.LockCount=-1};
static struct print_printer_provider provider;

/* Internal binder exported only in the explicitly built guest fixture.
 * A trusted caller has to designate this profile as the guest default. */
DWORD WINAPI ExecuteConfigureDefaultPrinter(uint64_t epoch,const struct print_printer_profile *profile)
{
    EnterCriticalSection(&profile_lock);
    DWORD status=print_printer_configure(&provider,epoch,profile);
    LeaveCriticalSection(&profile_lock);
    return status;
}

void WINAPI ExecuteClearDefaultPrinter(void)
{
    EnterCriticalSection(&profile_lock);
    print_printer_shutdown(&provider);
    LeaveCriticalSection(&profile_lock);
}

static SIZE_T chars(const WCHAR *value)
{
    SIZE_T n=0;
    while (value[n]) ++n;
    return n;
}

struct default_settings {
    DEVMODEW mode;
    struct print_printer_profile profile;
    struct {
        DRIVER_INFO_1W info;
        WCHAR name[64];
    } driver;
};

static DWORD snapshot_default(struct default_settings *settings)
{
    struct print_printer_handle handle;
    DWORD status=ERROR_FILE_NOT_FOUND, needed;
    EnterCriticalSection(&profile_lock);
    if (provider.active && provider.profile.device_id) {
        status=print_printer_open(&provider,provider.profile.name,chars(provider.profile.name),&handle);
        if (!status) {
            status=print_printer_get_devmode(&provider,handle,&settings->mode);
            if (!status) status=print_printer_get_profile(&provider,handle,&settings->profile);
            if (!status) status=print_printer_get_driver(&provider,handle,1,&settings->driver,
                sizeof(settings->driver),&needed);
            print_printer_close(&provider,handle);
        }
    }
    LeaveCriticalSection(&profile_lock);
    return status;
}

static BOOL have_default(void)
{
    EnterCriticalSection(&profile_lock);
    const BOOL available=provider.active && provider.profile.device_id!=0;
    LeaveCriticalSection(&profile_lock);
    return available;
}

static BOOL valid_guest_window(HWND owner)
{
    typedef BOOL (WINAPI *is_window)(HWND);
    const HMODULE user=GetModuleHandleW(L"user32.dll");
    is_window query=user ? (is_window)GetProcAddress(user,"IsWindow") : NULL;
    return owner && query && query(owner);
}

static DWORD create_metadata(const struct default_settings *settings,HGLOBAL *mode,HGLOBAL *names)
{
    const struct print_name driver={settings->driver.info.pName,chars(settings->driver.info.pName)};
    const struct print_name device={settings->profile.name,chars(settings->profile.name)};
    /* There is no output port or authorized destination for metadata. */
    const struct print_name output={L"",0};
    const SIZE_T bytes=print_write_devnames(NULL,0,driver,device,output,TRUE);
    if (!bytes) return PDERR_RETDEFFAILURE;

    DWORD status=CDERR_MEMALLOCFAILURE;
    HGLOBAL temp_mode=GlobalAlloc(GMEM_MOVEABLE,sizeof(settings->mode));
    HGLOBAL temp_names=NULL;
    if (!temp_mode) return status;
    temp_names=GlobalAlloc(GMEM_MOVEABLE,bytes);
    if (!temp_names) goto fail;

    status=CDERR_MEMLOCKFAILURE;
    DEVMODEW *raw_mode=GlobalLock(temp_mode);
    if (!raw_mode) goto fail;
    void *raw_names=GlobalLock(temp_names);
    if (!raw_names) {
        GlobalUnlock(temp_mode);
        goto fail;
    }
    BYTE *dst=(BYTE *)raw_mode;
    const BYTE *src=(const BYTE *)&settings->mode;
    for (SIZE_T i=0;i<sizeof(settings->mode);++i) dst[i]=src[i];
    const SIZE_T written=print_write_devnames(raw_names,bytes,driver,device,output,TRUE);
    GlobalUnlock(temp_names);
    GlobalUnlock(temp_mode);
    if (written!=bytes) {
        status=PDERR_RETDEFFAILURE;
        goto fail;
    }
    *mode=temp_mode;
    *names=temp_names;
    return 0;

fail:
    if (temp_names) GlobalFree(temp_names);
    GlobalFree(temp_mode);
    return status;
}

static BOOL page_failure(DWORD extended,DWORD win32)
{
    COMDLG32_SetCommDlgExtendedError(extended);
    if (win32) SetLastError(win32);
    return FALSE;
}

static HRESULT print_failure(HRESULT result,DWORD extended,DWORD win32)
{
    COMDLG32_SetCommDlgExtendedError(extended);
    if (win32) SetLastError(win32);
    return result;
}

static LONG margin_units(LONG tenth_mm,DWORD units)
{
    /* Wine uses MulDiv(,1000,254); this equivalent nonnegative conversion
     * rounds once to nearest and the provider validates the smaller bounds. */
    return units==PSD_INHUNDREDTHSOFMILLIMETERS ? tenth_mm*10 :
        (LONG)(((int64_t)tenth_mm*1000+127)/254);
}

BOOL WINAPI ExecutePageSetupDlgW(LPPAGESETUPDLGW setup)
{
    if (!setup) return page_failure(CDERR_INITIALIZATION,ERROR_INVALID_PARAMETER);
    if (setup->lStructSize!=sizeof(*setup)) return page_failure(CDERR_STRUCTSIZE,ERROR_INVALID_PARAMETER);
    const DWORD flags=setup->Flags;
    if (((flags&PSD_ENABLEPAGEPAINTHOOK) && !setup->lpfnPagePaintHook) ||
        ((flags&PSD_ENABLEPAGESETUPHOOK) && !setup->lpfnPageSetupHook))
        return page_failure(CDERR_NOHOOK,ERROR_INVALID_PARAMETER);
    if ((flags&PSD_RETURNDEFAULT) && (setup->hDevMode || setup->hDevNames))
        return page_failure(PDERR_RETDEFFAILURE,ERROR_INVALID_PARAMETER);
    if (setup->hwndOwner && !valid_guest_window(setup->hwndOwner))
        return page_failure(CDERR_DIALOGFAILURE,ERROR_INVALID_WINDOW_HANDLE);
    if (!(flags&PSD_RETURNDEFAULT)) {
        if ((!setup->hDevMode || !setup->hDevNames) && !have_default())
            return page_failure(PDERR_NODEFAULTPRN,ERROR_FILE_NOT_FOUND);
        return page_failure(CDERR_DIALOGFAILURE,ERROR_NOT_SUPPORTED);
    }

    struct default_settings settings;
    DWORD status=snapshot_default(&settings);
    if (status==ERROR_FILE_NOT_FOUND) return page_failure(PDERR_NODEFAULTPRN,status);
    if (status) return page_failure(PDERR_RETDEFFAILURE,status);
    const DWORD units=flags&(PSD_INHUNDREDTHSOFMILLIMETERS|PSD_INTHOUSANDTHSOFINCHES);
    if (units==(PSD_INHUNDREDTHSOFMILLIMETERS|PSD_INTHOUSANDTHSOFINCHES))
        return page_failure(CDERR_DIALOGFAILURE,ERROR_INVALID_PARAMETER);
    /* The compact guest does not implement LOCALE_IMEASURE or dialog hooks.
     * Leave the caller's requested margins and template untouched. */
    if (!units || (flags&(PSD_ENABLEPAGESETUPHOOK|PSD_ENABLEPAGEPAINTHOOK|PSD_ENABLEPAGESETUPTEMPLATE|
        PSD_ENABLEPAGESETUPTEMPLATEHANDLE|PSD_MINMARGINS)))
        return page_failure(CDERR_DIALOGFAILURE,ERROR_NOT_SUPPORTED);

    struct print_devmode mode;
    POINT paper;
    if (!print_read_devmode(&settings.mode,sizeof(settings.mode),&mode) ||
        !print_page_size(&mode,settings.profile.width_tenth_mm,settings.profile.length_tenth_mm,
            DMORIENT_PORTRAIT,units,&paper))
        return page_failure(PDERR_RETDEFFAILURE,ERROR_INVALID_DATA);
    RECT minimum={margin_units(settings.profile.left_tenth_mm,units),margin_units(settings.profile.top_tenth_mm,units),
        margin_units(settings.profile.right_tenth_mm,units),margin_units(settings.profile.bottom_tenth_mm,units)};
    if (settings.mode.dmOrientation==DMORIENT_LANDSCAPE) {
        /* Only portrait is currently returned by this provider. */
        return page_failure(PDERR_RETDEFFAILURE,ERROR_NOT_SUPPORTED);
    }

    HGLOBAL mode_handle,names_handle;
    status=create_metadata(&settings,&mode_handle,&names_handle);
    if (status) return page_failure(status,status==CDERR_MEMALLOCFAILURE ? ERROR_NOT_ENOUGH_MEMORY : 0);
    setup->hDevMode=mode_handle;
    setup->hDevNames=names_handle;
    setup->ptPaperSize=paper;
    setup->rtMinMargin=minimum;
    COMDLG32_SetCommDlgExtendedError(0);
    return TRUE;
}

HRESULT WINAPI ExecutePrintDlgExW(LPPRINTDLGEXW print)
{
    if (!print || print->lStructSize!=sizeof(*print)) return E_INVALIDARG;
    if (!valid_guest_window(print->hwndOwner)) return E_HANDLE;
    if (print->nStartPage!=START_PAGE_GENERAL && !print->nPropertyPages) return E_INVALIDARG;
    if (!(print->Flags&PD_NOPAGENUMS) && (!print->nMaxPageRanges || !print->lpPageRanges))
        return E_INVALIDARG;
    if (print->nPageRanges>print->nMaxPageRanges) return E_INVALIDARG;
    if ((print->Flags&PD_RETURNDEFAULT) && (print->hDevMode || print->hDevNames))
        return print_failure(E_INVALIDARG,PDERR_RETDEFFAILURE,ERROR_INVALID_PARAMETER);
    if (!(print->Flags&PD_RETURNDEFAULT)) {
        if (!print->hDevMode && !print->hDevNames && !have_default())
            return print_failure(E_FAIL,PDERR_NODEFAULTPRN,ERROR_FILE_NOT_FOUND);
        return print_failure(E_NOTIMPL,CDERR_DIALOGFAILURE,ERROR_NOT_SUPPORTED);
    }

    struct default_settings settings;
    DWORD status=snapshot_default(&settings);
    if (status==ERROR_FILE_NOT_FOUND) return print_failure(E_FAIL,PDERR_NODEFAULTPRN,status);
    if (status) return print_failure(E_FAIL,PDERR_RETDEFFAILURE,status);
    if ((print->Flags&(PD_RETURNDC|PD_RETURNIC|PD_PRINTTOFILE|PD_ENABLEPRINTTEMPLATE|PD_ENABLEPRINTTEMPLATEHANDLE|
        PD_PAGENUMS|PD_SELECTION|PD_CURRENTPAGE)) || print->lpCallback ||
        print->nPropertyPages || print->lphPropertyPages || print->nPageRanges ||
        print->nStartPage!=START_PAGE_GENERAL)
        return print_failure(E_NOTIMPL,CDERR_DIALOGFAILURE,ERROR_NOT_SUPPORTED);

    HGLOBAL mode_handle,names_handle;
    status=create_metadata(&settings,&mode_handle,&names_handle);
    if (status) return print_failure(status==CDERR_MEMALLOCFAILURE ? E_OUTOFMEMORY : E_FAIL,
        status,status==CDERR_MEMALLOCFAILURE ? ERROR_NOT_ENOUGH_MEMORY : 0);
    print->hDevMode=mode_handle;
    print->hDevNames=names_handle;
    /* Pinned Wine only writes dwResultAction in the interactive branch. */
    COMDLG32_SetCommDlgExtendedError(0);
    return S_OK;
}
