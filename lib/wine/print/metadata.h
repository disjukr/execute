#ifndef EXECUTE_PRINT_METADATA_H
#define EXECUTE_PRINT_METADATA_H

#include <stddef.h>
#include <windows.h>
#include <commdlg.h>

struct print_devmode {
    WORD public_bytes, driver_bytes;
    DWORD fields;
    short orientation, paper, width_tenth_mm, length_tenth_mm;
};

struct print_name_view {
    WORD offset;     /* UTF-16 code units from the DEVNAMES header */
    size_t length;   /* UTF-16 code units, excluding the NUL */
};

struct print_devnames {
    struct print_name_view driver, device, output;
    WORD flags;
};

struct print_name {
    const WCHAR *text;
    size_t length;
};

/* Input bytes may be unaligned. Output views are published only on success. */
BOOL print_read_devmode(const void *bytes, size_t size, struct print_devmode *out);
BOOL print_read_devnames(const void *bytes, size_t size, struct print_devnames *out);

/* Return required bytes, or zero for invalid input. Short output is left
 * untouched; NULL/0 measures. The three input strings must not alias output. */
size_t print_write_devnames(void *bytes, size_t capacity,
                            struct print_name driver, struct print_name device,
                            struct print_name output, BOOL is_default);

/* The backend resolves the requested paper code to portrait dimensions in
 * tenths of mm. A mode may override either dimension and the orientation.
 * units is exactly one of the two explicit PAGESETUPDLGW unit flags. */
BOOL print_page_size(const struct print_devmode *mode, LONG width_tenth_mm, LONG length_tenth_mm,
                     short orientation, DWORD units, POINT *out);

#endif
