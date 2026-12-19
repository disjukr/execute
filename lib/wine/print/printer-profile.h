#ifndef EXECUTE_PRINTER_PROFILE_H
#define EXECUTE_PRINTER_PROFILE_H

#include <stdint.h>
#include <windows.h>
#include <winspool.h>

#define PRINT_PRINTER_MAX_OPEN 32

struct print_printer_profile {
    uint64_t device_id;              /* Stable embedding-selected ID, not a Windows queue name. */
    WCHAR name[CCHDEVICENAME];
    LONG width_tenth_mm, length_tenth_mm;
    LONG left_tenth_mm, top_tenth_mm, right_tenth_mm, bottom_tenth_mm;
    short x_dpi, y_dpi;
};

struct print_printer_provider {
    struct print_printer_profile profile;
    uint64_t epoch, next;
    uint64_t open[PRINT_PRINTER_MAX_OPEN];
    BOOL active;
};

struct print_printer_metrics {
    SIZE sheet_pixels;
    RECT printable_pixels;  /* Right/bottom exclusive, full-sheet coordinates. */
};

struct print_printer_handle {
    const struct print_printer_provider *owner;
    uint64_t epoch, generation;
};

/* Internal, serialized guest-side provider. Start with zeroed storage; the
 * caller assigns a strictly increasing epoch for each lifetime. Configuring
 * NULL means no printer. Invalid configuration does not change the provider. */
DWORD print_printer_configure(struct print_printer_provider *provider, uint64_t epoch,
                             const struct print_printer_profile *profile);
void print_printer_shutdown(struct print_printer_provider *provider);

/* Exact canonical name from the provider, no registry/global queue enumeration.
 * The future Winspool boundary handles guest strings and Windows name folding. */
DWORD print_printer_open(struct print_printer_provider *provider, const WCHAR *name, size_t length,
                        struct print_printer_handle *out);
DWORD print_printer_close(struct print_printer_provider *provider, struct print_printer_handle handle);
DWORD print_printer_get_profile(const struct print_printer_provider *provider, struct print_printer_handle handle,
                               struct print_printer_profile *out);

/* Physical coordinates expressed at the profile's X/Y DPI, rounding positions
 * consistently to nearest pixels. Does not allocate a device context. */
DWORD print_printer_get_metrics(const struct print_printer_provider *provider, struct print_printer_handle handle,
                               struct print_printer_metrics *out);

/* Supported levels: GetPrinterW 4, GetPrinterDriverW 1. Output pointers refer
 * only to strings in the supplied guest buffer. Short buffers remain untouched.
 * 'needed' and output storage must not alias the provider or each other. */
DWORD print_printer_get_info(const struct print_printer_provider *provider, struct print_printer_handle handle,
                            DWORD level, void *bytes, DWORD capacity, DWORD *needed);
DWORD print_printer_info_4(const struct print_printer_profile *profile, void *bytes, DWORD capacity, DWORD *needed);
DWORD print_printer_get_driver(const struct print_printer_provider *provider, struct print_printer_handle handle,
                              DWORD level, void *bytes, DWORD capacity, DWORD *needed);
DWORD print_printer_get_devmode(const struct print_printer_provider *provider, struct print_printer_handle handle,
                               DEVMODEW *out);

#endif
