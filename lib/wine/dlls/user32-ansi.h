/* Preserve integer resource IDs when adapting ANSI calls to desktop USER32. */
HCURSOR WINAPI LoadCursorA(HINSTANCE instance,LPCSTR name)
{
    if (IS_INTRESOURCE(name)) return LoadCursorW(instance,(LPCWSTR)name);
    WCHAR *wide=caption_to_wide(name);
    if (!wide) return NULL;
    HCURSOR cursor=LoadCursorW(instance,wide);
    HeapFree(GetProcessHeap(),0,wide);
    return cursor;
}

int WINAPI MessageBoxA(HWND hwnd,LPCSTR text,LPCSTR title,UINT flags)
{
    WCHAR *message=text ? caption_to_wide(text) : NULL;
    WCHAR *caption=title ? caption_to_wide(title) : NULL;
    int result=0;
    if ((!text || message) && (!title || caption))
        result=MessageBoxW(hwnd,message,caption,flags);
    if (message) HeapFree(GetProcessHeap(),0,message);
    if (caption) HeapFree(GetProcessHeap(),0,caption);
    return result;
}

static struct wm_char_mapping_data *get_wmchar_data(BOOL create)
{
    struct guest_user_thread *thread=get_guest_user_thread(create);
    return thread ? &thread->wmchar : NULL;
}

#include "wine-user32-ansi.inc"
