#include "metadata.h"
#include <limits.h>
#include <stdint.h>

static WORD load16(const BYTE *bytes, size_t at)
{
    return bytes[at] | ((WORD)bytes[at + 1] << 8);
}

static DWORD load32(const BYTE *bytes, size_t at)
{
    return load16(bytes, at) | ((DWORD)load16(bytes, at + 2) << 16);
}

static void store16(BYTE *bytes, size_t at, WORD value)
{
    bytes[at] = (BYTE)value;
    bytes[at + 1] = (BYTE)(value >> 8);
}

BOOL print_read_devmode(const void *bytes, size_t size, struct print_devmode *out)
{
    const BYTE *p = bytes;
    const size_t fields = offsetof(DEVMODEW, dmFields);
    struct print_devmode mode = {0};

    if (!p || !out || size < fields + sizeof(DWORD)) return FALSE;
    mode.public_bytes = load16(p, offsetof(DEVMODEW, dmSize));
    mode.driver_bytes = load16(p, offsetof(DEVMODEW, dmDriverExtra));
    if (mode.public_bytes < fields + sizeof(DWORD) || mode.public_bytes > size ||
        mode.driver_bytes > size - mode.public_bytes) return FALSE;
    mode.fields = load32(p, fields);

#define READ_FIELD(flag, member, dest) do {                           \
    if (mode.fields & (flag)) {                                      \
        const size_t offset = offsetof(DEVMODEW, member);             \
        if (offset + sizeof(short) > mode.public_bytes) return FALSE;\
        mode.dest = (short)load16(p, offset);                         \
    }                                                                \
} while (0)
    READ_FIELD(DM_ORIENTATION, dmOrientation, orientation);
    READ_FIELD(DM_PAPERSIZE, dmPaperSize, paper);
    READ_FIELD(DM_PAPERWIDTH, dmPaperWidth, width_tenth_mm);
    READ_FIELD(DM_PAPERLENGTH, dmPaperLength, length_tenth_mm);
#undef READ_FIELD
    if ((mode.fields & DM_ORIENTATION) &&
        mode.orientation != DMORIENT_PORTRAIT && mode.orientation != DMORIENT_LANDSCAPE)
        return FALSE;
    if (mode.paper < 0 ||
        ((mode.fields & DM_PAPERWIDTH) && mode.width_tenth_mm <= 0) ||
        ((mode.fields & DM_PAPERLENGTH) && mode.length_tenth_mm <= 0)) return FALSE;

    *out = mode;
    return TRUE;
}

static BOOL read_name(const BYTE *p, size_t words, WORD offset, struct print_name_view *view)
{
    if (offset < sizeof(DEVNAMES) / sizeof(WCHAR)) return FALSE;
    for (size_t i = offset; i < words; ++i) {
        if (!load16(p, i * sizeof(WCHAR))) {
            *view = (struct print_name_view){offset, i - offset};
            return TRUE;
        }
    }
    return FALSE;
}

BOOL print_read_devnames(const void *bytes, size_t size, struct print_devnames *out)
{
    const BYTE *p = bytes;
    struct print_devnames names;
    if (!p || !out || size < sizeof(DEVNAMES)) return FALSE;
    const size_t words = size / sizeof(WCHAR);
    if (!read_name(p, words, load16(p, offsetof(DEVNAMES, wDriverOffset)), &names.driver) ||
        !read_name(p, words, load16(p, offsetof(DEVNAMES, wDeviceOffset)), &names.device) ||
        !read_name(p, words, load16(p, offsetof(DEVNAMES, wOutputOffset)), &names.output)) return FALSE;
    names.flags = load16(p, offsetof(DEVNAMES, wDefault));
    *out = names;
    return TRUE;
}

size_t print_write_devnames(void *bytes, size_t capacity, struct print_name driver, struct print_name device,
                            struct print_name output, BOOL is_default)
{
    const struct print_name input[] = {driver, device, output};
    const size_t header_offsets[] = {offsetof(DEVNAMES, wDriverOffset), offsetof(DEVNAMES, wDeviceOffset),
                                     offsetof(DEVNAMES, wOutputOffset)};
    WORD offsets[3];
    size_t words = sizeof(DEVNAMES) / sizeof(WCHAR);

    if (!bytes && capacity) return 0;
    for (size_t i = 0; i < 3; ++i) {
        if (words > USHRT_MAX || input[i].length >= SIZE_MAX - words ||
            (input[i].length && !input[i].text)) return 0;
        offsets[i] = (WORD)words;
        words += input[i].length + 1;
    }
    if (words > SIZE_MAX / sizeof(WCHAR)) return 0;
    for (size_t i = 0; i < 3; ++i)
        for (size_t j = 0; j < input[i].length; ++j)
            if (!input[i].text[j]) return 0;

    const size_t required = words * sizeof(WCHAR);
    if (capacity < required) return required;
    BYTE *p = bytes;
    store16(p, offsetof(DEVNAMES, wDefault), is_default ? DN_DEFAULTPRN : 0);
    for (size_t i = 0; i < 3; ++i) {
        store16(p, header_offsets[i], offsets[i]);
        for (size_t j = 0; j < input[i].length; ++j)
            store16(p, (offsets[i] + j) * sizeof(WCHAR), input[i].text[j]);
        store16(p, (offsets[i] + input[i].length) * sizeof(WCHAR), 0);
    }
    return required;
}

BOOL print_page_size(const struct print_devmode *mode, LONG width_tenth_mm, LONG length_tenth_mm,
                     short orientation, DWORD units, POINT *out)
{
    if (!out || (units != PSD_INHUNDREDTHSOFMILLIMETERS && units != PSD_INTHOUSANDTHSOFINCHES))
        return FALSE;
    if (mode) {
        if (mode->fields & DM_ORIENTATION) orientation = mode->orientation;
        if (mode->fields & DM_PAPERWIDTH) width_tenth_mm = mode->width_tenth_mm;
        if (mode->fields & DM_PAPERLENGTH) length_tenth_mm = mode->length_tenth_mm;
    }

    if (width_tenth_mm <= 0 || length_tenth_mm <= 0 ||
        (orientation != DMORIENT_PORTRAIT && orientation != DMORIENT_LANDSCAPE)) return FALSE;

    int64_t width = width_tenth_mm, length = length_tenth_mm;
    if (units == PSD_INHUNDREDTHSOFMILLIMETERS) {
        width *= 10;
        length *= 10;
    } else { /* 1 tenth of a mm = 500/127 thousandths of an inch. */
        width = (width * 500 + 63) / 127;
        length = (length * 500 + 63) / 127;
    }
    if (width > INT32_MAX || length > INT32_MAX) return FALSE;
    *out = orientation == DMORIENT_LANDSCAPE ? (POINT){(LONG)length, (LONG)width}
                                           : (POINT){(LONG)width, (LONG)length};
    return TRUE;
}
