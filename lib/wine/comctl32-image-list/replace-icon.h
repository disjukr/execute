#include "../shell-image-lists/icon32.h"

__declspec(dllimport) UINT WINAPI ExecuteReadImageListIcon(HICON, BYTE *, UINT);
__declspec(dllimport) BOOL WINAPI ExecuteBlendImageListIcon(HDC, int, int, int, int,
                                                           HDC, int, int, int, int, BLENDFUNCTION);

INT WINAPI ImageList_ReplaceIcon(HIMAGELIST handle, INT index, HICON icon)
{
    enum { ico_capacity = 22 + 40 + 32 * 32 * 4 + 32 * 4 };
    struct image_list *list = hold_list(handle);
    if (!list) return -1;
    struct image_strip *strip = NULL, *replaced = NULL;
    BYTE *ico = NULL;
    INT result = -1;
    const UINT edge = list->width;
    if (!icon || index < -1 || index >= list->count || list->count == INT_MAX ||
        edge != (UINT)list->height || (edge != 16 && edge != 32)) goto done;
#ifdef COMCTL_ALPHA_PAIR
    if (list->pair_owned) goto done;
#endif
    ico = HeapAlloc(GetProcessHeap(), 0, ico_capacity);
    if (!ico) goto done;
    UINT bytes = ExecuteReadImageListIcon(icon, ico, ico_capacity);
    if (!bytes) goto done;

    strip = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*strip));
    if (!strip) goto done;
    strip->dc = CreateCompatibleDC(NULL);
    if (!strip->dc) goto done;
    const BITMAPINFO info = {.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER),
        .biWidth = edge, .biHeight = -(LONG)edge, .biPlanes = 1, .biBitCount = 32,
        .biCompression = BI_RGB}};
    BYTE *pixels = NULL, mask[32 * 4];
    strip->bitmap = CreateDIBSection(strip->dc, &info, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
    if (!strip->bitmap || !pixels || !SelectObject(strip->dc, strip->bitmap) ||
        !execute_shell_icon32_decode(ico, bytes, edge, pixels, edge * edge * 4, mask, edge * 4)) goto done;

    RtlEnterCriticalSection(&registry_lock);
    result = index == -1 ? list->count++ : index;
    strip->first = result;
    strip->count = 1;
    strip->icon = TRUE;
    strip->pixels = (DWORD *)pixels;
    strip->stride = edge;
    struct image_strip **link = &list->first;
    for (; *link; link = &(*link)->next) {
        if ((*link)->icon && (*link)->first == result) {
            replaced = *link;
            *link = replaced->next;
            if (list->last == replaced) list->last = NULL;
            break;
        }
    }
    /* The single-image strip shadows ordinary bitmap strips at this index. */
    strip->next = list->first;
    list->first = strip;
    if (!list->last) {
        list->last = strip;
        while (list->last->next) list->last = list->last->next;
    }
    RtlLeaveCriticalSection(&registry_lock);
    strip = NULL;
done:
    if (ico) HeapFree(GetProcessHeap(), 0, ico);
    if (strip) free_strip(strip);
    if (replaced) free_strip(replaced);
    release_held(list);
    return result;
}

static HRESULT WINAPI replace_icon_com(IImageList *list, INT i, HICON icon, INT *index)
{
    if (!index) return E_POINTER;
    INT result = ImageList_ReplaceIcon((HIMAGELIST)list, i, icon);
    if (result < 0) return E_FAIL;
    *index = result;
    return S_OK;
}
