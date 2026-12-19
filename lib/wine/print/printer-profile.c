#include "printer-profile.h"

static const WCHAR raster_driver[] = L"Execute raster PDF";

static size_t name_length(const WCHAR *name)
{
    for (size_t i = 0; i < CCHDEVICENAME; ++i)
        if (!name[i]) return i;
    return CCHDEVICENAME;
}

static BOOL valid_name(const WCHAR *name)
{
    const size_t length = name_length(name);
    if (!length || length == CCHDEVICENAME) return FALSE;
    for (size_t i = 0; i < length; ++i) {
        const WCHAR ch = name[i];
        if (ch < 32 || ch == '\\' || ch == ',') return FALSE; /* No server/port qualifiers. */
        if (ch >= 0xd800 && ch <= 0xdbff) {
            if (++i == length || name[i] < 0xdc00 || name[i] > 0xdfff) return FALSE;
        } else if (ch >= 0xdc00 && ch <= 0xdfff) return FALSE;
    }
    return TRUE;
}

static BOOL valid_axis(LONG size, LONG leading, LONG trailing, short dpi)
{
    /* DEVMODEW paper measurements are signed SHORT. The PDF sink's minimum
     * MediaBox extent is 3 pt (11 tenths of a millimeter after rounding up). */
    if (size < 11 || size > INT16_MAX || leading < 0 || trailing < 0 ||
        leading >= size || trailing >= size - leading || dpi <= 0) return FALSE;
    return (int64_t)(size - leading - trailing) * dpi >= 254; /* At least one printable pixel. */
}

DWORD print_printer_configure(struct print_printer_provider *provider, uint64_t epoch,
                             const struct print_printer_profile *profile)
{
    if (!provider || !epoch) return ERROR_INVALID_PARAMETER;
    if (provider->active) return ERROR_BUSY;
    if (epoch <= provider->epoch) return ERROR_INVALID_PARAMETER;
    if (profile && (!profile->device_id || !valid_name(profile->name) ||
        !valid_axis(profile->width_tenth_mm, profile->left_tenth_mm, profile->right_tenth_mm, profile->x_dpi) ||
        !valid_axis(profile->length_tenth_mm, profile->top_tenth_mm, profile->bottom_tenth_mm, profile->y_dpi)))
        return ERROR_INVALID_DATA;

    const size_t length = profile ? name_length(profile->name) : 0;
    if (profile) provider->profile = *profile;
    else provider->profile.device_id = 0;
    for (size_t i = length; i < CCHDEVICENAME; ++i) provider->profile.name[i] = 0;
    provider->epoch = epoch;
    provider->active = TRUE;
    provider->next = 1;
    for (size_t i = 0; i < PRINT_PRINTER_MAX_OPEN; ++i) provider->open[i] = 0;
    return ERROR_SUCCESS;
}

void print_printer_shutdown(struct print_printer_provider *provider)
{
    if (!provider) return;
    provider->active = FALSE;
    provider->profile.device_id = 0;
    for (size_t i = 0; i < PRINT_PRINTER_MAX_OPEN; ++i) provider->open[i] = 0;
}

static size_t find_handle(const struct print_printer_provider *provider, struct print_printer_handle handle)
{
    if (!provider || provider != handle.owner || !provider->active || provider->epoch != handle.epoch ||
        !handle.generation) return PRINT_PRINTER_MAX_OPEN;
    for (size_t i = 0; i < PRINT_PRINTER_MAX_OPEN; ++i)
        if (provider->open[i] == handle.generation) return i;
    return PRINT_PRINTER_MAX_OPEN;
}

DWORD print_printer_open(struct print_printer_provider *provider, const WCHAR *name, size_t length,
                        struct print_printer_handle *out)
{
    if (!provider || !out) return ERROR_INVALID_PARAMETER;
    if (!provider->active || !provider->profile.device_id || !name ||
        length != name_length(provider->profile.name)) return ERROR_INVALID_PRINTER_NAME;
    for (size_t i = 0; i < length; ++i)
        if (name[i] != provider->profile.name[i]) return ERROR_INVALID_PRINTER_NAME;

    if (provider->next)
        for (size_t i = 0; i < PRINT_PRINTER_MAX_OPEN; ++i)
            if (!provider->open[i]) {
                const uint64_t generation = provider->next++;
                provider->open[i] = generation;
                *out = (struct print_printer_handle){provider, provider->epoch, generation};
                return ERROR_SUCCESS;
            }
    return ERROR_TOO_MANY_OPEN_FILES;
}

DWORD print_printer_close(struct print_printer_provider *provider, struct print_printer_handle handle)
{
    const size_t i = find_handle(provider, handle);
    if (i == PRINT_PRINTER_MAX_OPEN) return ERROR_INVALID_HANDLE;
    provider->open[i] = 0;
    return ERROR_SUCCESS;
}

DWORD print_printer_get_profile(const struct print_printer_provider *provider, struct print_printer_handle handle,
                               struct print_printer_profile *out)
{
    if (find_handle(provider, handle) == PRINT_PRINTER_MAX_OPEN) return ERROR_INVALID_HANDLE;
    if (!out) return ERROR_INVALID_PARAMETER;
    *out = provider->profile;
    return ERROR_SUCCESS;
}

static LONG pixels(LONG tenth_mm, short dpi)
{
    return (LONG)(((int64_t)tenth_mm * dpi + 127) / 254);
}

DWORD print_printer_get_metrics(const struct print_printer_provider *provider, struct print_printer_handle handle,
                               struct print_printer_metrics *out)
{
    if (find_handle(provider, handle) == PRINT_PRINTER_MAX_OPEN) return ERROR_INVALID_HANDLE;
    if (!out) return ERROR_INVALID_PARAMETER;
    const struct print_printer_profile *profile = &provider->profile;
    const short x_dpi = profile->x_dpi, y_dpi = profile->y_dpi;
    *out = (struct print_printer_metrics){
        .sheet_pixels = { pixels(profile->width_tenth_mm, x_dpi), pixels(profile->length_tenth_mm, y_dpi) },
        .printable_pixels = {
            pixels(profile->left_tenth_mm, x_dpi),
            pixels(profile->top_tenth_mm, y_dpi),
            pixels(profile->width_tenth_mm - profile->right_tenth_mm, x_dpi),
            pixels(profile->length_tenth_mm - profile->bottom_tenth_mm, y_dpi),
        },
    };
    return ERROR_SUCCESS;
}

static DWORD buffer_check(void *bytes, DWORD capacity, DWORD *needed, DWORD size, size_t alignment)
{
    *needed = size;
    if (capacity < size) return ERROR_INSUFFICIENT_BUFFER;
    if (!bytes || (uintptr_t)bytes % alignment) return ERROR_INVALID_PARAMETER;
    return ERROR_SUCCESS;
}

static void copy_bytes(void *output, const void *input, size_t size)
{
    BYTE *dst = output;
    const BYTE *src = input;
    for (size_t i = 0; i < size; ++i) dst[i] = src[i];
}

static void zero_bytes(void *bytes, size_t size)
{
    BYTE *p = bytes;
    for (size_t i = 0; i < size; ++i) p[i] = 0;
}

DWORD print_printer_get_info(const struct print_printer_provider *provider, struct print_printer_handle handle,
                            DWORD level, void *bytes, DWORD capacity, DWORD *needed)
{
    if (find_handle(provider, handle) == PRINT_PRINTER_MAX_OPEN) return ERROR_INVALID_HANDLE;
    if (!needed) return ERROR_INVALID_PARAMETER;
    if (level != 4) return ERROR_INVALID_LEVEL;
    return print_printer_info_4(&provider->profile, bytes, capacity, needed);
}

DWORD print_printer_info_4(const struct print_printer_profile *profile, void *bytes, DWORD capacity, DWORD *needed)
{
    if (!profile || !needed || !valid_name(profile->name)) return ERROR_INVALID_PARAMETER;
    const size_t words = name_length(profile->name) + 1;
    const DWORD size = (DWORD)(sizeof(PRINTER_INFO_4W) + words * sizeof(WCHAR));
    const DWORD status = buffer_check(bytes, capacity, needed, size, _Alignof(PRINTER_INFO_4W));
    if (status != ERROR_SUCCESS) return status;

    PRINTER_INFO_4W info;
    zero_bytes(&info, sizeof(info));
    info.pPrinterName = (WCHAR *)((BYTE *)bytes + sizeof(info));
    info.Attributes = PRINTER_ATTRIBUTE_LOCAL;
    copy_bytes(bytes, &info, sizeof(info));
    copy_bytes(info.pPrinterName, profile->name, words * sizeof(WCHAR));
    return ERROR_SUCCESS;
}

DWORD print_printer_get_driver(const struct print_printer_provider *provider, struct print_printer_handle handle,
                              DWORD level, void *bytes, DWORD capacity, DWORD *needed)
{
    if (find_handle(provider, handle) == PRINT_PRINTER_MAX_OPEN) return ERROR_INVALID_HANDLE;
    if (!needed) return ERROR_INVALID_PARAMETER;
    if (level != 1) return ERROR_INVALID_LEVEL;
    const DWORD size = sizeof(DRIVER_INFO_1W) + sizeof(raster_driver);
    const DWORD status = buffer_check(bytes, capacity, needed, size, _Alignof(DRIVER_INFO_1W));
    if (status != ERROR_SUCCESS) return status;

    DRIVER_INFO_1W driver;
    driver.pName = (WCHAR *)((BYTE *)bytes + sizeof(driver));
    copy_bytes(bytes, &driver, sizeof(driver));
    copy_bytes(driver.pName, raster_driver, sizeof(raster_driver));
    return ERROR_SUCCESS;
}

DWORD print_printer_get_devmode(const struct print_printer_provider *provider, struct print_printer_handle handle,
                               DEVMODEW *out)
{
    if (find_handle(provider, handle) == PRINT_PRINTER_MAX_OPEN) return ERROR_INVALID_HANDLE;
    if (!out) return ERROR_INVALID_PARAMETER;
    const struct print_printer_profile *profile = &provider->profile;
    zero_bytes(out, sizeof(*out));
    for (size_t i = 0; i < CCHDEVICENAME; ++i) out->dmDeviceName[i] = profile->name[i];
    out->dmSpecVersion = DM_SPECVERSION;
    out->dmSize = sizeof(*out);
    out->dmFields = DM_ORIENTATION | DM_PAPERWIDTH | DM_PAPERLENGTH | DM_PRINTQUALITY | DM_YRESOLUTION;
    out->dmOrientation = DMORIENT_PORTRAIT;
    out->dmPaperWidth = (short)profile->width_tenth_mm;
    out->dmPaperLength = (short)profile->length_tenth_mm;
    out->dmPrintQuality = profile->x_dpi;
    out->dmYResolution = profile->y_dpi;
    return ERROR_SUCCESS;
}
