#define INITGUID
#include <windows.h>
#include <wincodecsdk.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#define __WINE_ALLOC_SIZE(argument) __attribute__((alloc_size(argument)))
#define __WINE_DEALLOC(function)
#define __WINE_MALLOC __attribute__((malloc))
#include "wine-gdiplus-api.inc"
#include "wine-png.h"

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define WARN(...) ((void)0)
#define ERR(...) ((void)0)
#include <wine/list.h>
#include "wine-gdiplus-layout.inc"

/* The Wine allocator uses the DLL's process heap. */
void *gdip_alloc(SIZE_T size) { return HeapAlloc(GetProcessHeap(), 0, size); }
void gdip_free(void *ptr) { if (ptr) HeapFree(GetProcessHeap(), 0, ptr); }
static void *gdip_calloc(SIZE_T count, SIZE_T size)
{
    if (size && count > SIZE_MAX / size) return NULL;
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, count * size);
}

static BOOL bitmap_span_valid(INT stride, UINT width, UINT height, INT bpp, const void *scan0)
{
    if (!scan0 || !width || !height || bpp <= 0 || bpp > 64 || width > (INT_MAX - 7) / bpp)
        return FALSE;
    LONGLONG pitch = stride < 0 ? -(LONGLONG)stride : stride;
    return pitch >= (width * bpp + 7) / 8 && pitch * height <= INT_MAX;
}

static GpStatus free_image_data(GpImage *image)
{
    if (!image) return InvalidParameter;
    if (image->type != ImageTypeBitmap) return ObjectBusy;
    GpBitmap *bitmap = (GpBitmap *)image;
    gdip_free(bitmap->bitmapbits);
    gdip_free(bitmap->own_bits);
    gdip_free(bitmap->prop_item);
    gdip_free(image->palette);
    return Ok;
}

#define malloc gdip_alloc
#define free gdip_free
#define calloc gdip_calloc
#include "wine-gdiplus.inc"
#include "wine-gdiplus-bitmap.inc"
#include "wine-gdiplus-startup.inc"
#include "gdiplus-bmp-encoder.h"
#include "gdiplus-icons.h"
#include "gdiplus-graphics.h"
#include "gdiplus-images.h"
#include "gdiplus-path.h"
#include "gdiplus-stream.h"
#include "gdiplus-text.h"
