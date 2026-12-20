/* Wine server clipboard state on the Execute window station. Only
 * Unicode text is transported. The embedding owns any native clipboard. */
static struct clipboard guest_clipboard;
static BYTE *clipboard_transfer;
static unsigned clipboard_capacity;

EXPORT("clipboardBuffer") BYTE *clipboard_buffer(unsigned size)
{
    if (!size || size>GUEST_CLIPBOARD_LIMIT) return NULL;
    if (size>clipboard_capacity) {
        BYTE *buffer=realloc(clipboard_transfer,size);
        if (!buffer) return NULL;
        clipboard_transfer=buffer;
        clipboard_capacity=size;
    }
    return clipboard_transfer;
}

static void close_guest_clipboard(void)
{
    guest_clipboard.rendering=0;
    guest_clipboard.open_thread=NULL;
    guest_clipboard.open_win=0;
    if (guest_clipboard.seqno!=guest_clipboard.open_seqno) notify_listeners(&guest_clipboard);
}

static void release_clipboard_window(user_handle_t window)
{
    remove_listener(&guest_clipboard,window);
    if (guest_clipboard.open_win==window) close_guest_clipboard();
    if (guest_clipboard.owner==window) {
        guest_clipboard.rendering=0;
        release_clipboard(&guest_clipboard);
    }
    if (guest_clipboard.viewer==window) guest_clipboard.viewer=0;
}

static bool has_delayed_text(user_handle_t hwnd)
{
    if (!hwnd || guest_clipboard.owner!=hwnd) return false;
    struct clip_format *entry=get_format(&guest_clipboard,CF_UNICODETEXT);
    return entry && !entry->data;
}

EXPORT("clipboardCommand") unsigned clipboard_command(unsigned tid,unsigned action,user_handle_t hwnd,
                                                       unsigned format,unsigned size)
{
    current=get_ptid_entry(tid);
    if (!current) return ERROR_INVALID_PARAMETER;
    struct clipboard *clip=&guest_clipboard;
    if (!clip->formats.next) list_init(&clip->formats);
    if (action==GUEST_CLIPBOARD_LISTEN || action==GUEST_CLIPBOARD_UNLISTEN) {
        struct window *w=hwnd ? get_user_object(hwnd,NTUSER_OBJ_WINDOW) : NULL;
        if (!w || w->handle!=hwnd || w->in_destroy || w->desktop!=display_desktop)
            return ERROR_INVALID_WINDOW_HANDLE;
        if (action==GUEST_CLIPBOARD_UNLISTEN)
            return remove_listener(clip,hwnd) ? 0 : ERROR_INVALID_PARAMETER;
        clear_error();
        add_listener(clip,hwnd);
        if (get_error()==STATUS_NO_MEMORY) return ERROR_NOT_ENOUGH_MEMORY;
        return get_error() ? ERROR_INVALID_PARAMETER : 0;
    }
    if (action==GUEST_CLIPBOARD_OPEN) {
        struct window *w=hwnd ? get_user_object(hwnd,NTUSER_OBJ_WINDOW) : NULL;
        /* WM_RENDERALLFORMATS can open the clipboard during owner teardown. */
        if (hwnd && (!w || w->handle!=hwnd || w->desktop!=display_desktop ||
            (w->in_destroy && (w->thread!=current || !has_delayed_text(hwnd)))))
            return ERROR_INVALID_WINDOW_HANDLE;
        if (clip->open_thread && (clip->open_thread!=current || clip->open_win!=hwnd))
            return ERROR_ACCESS_DENIED;
        if (!clip->open_thread) clip->open_seqno=clip->seqno;
        clip->open_win=hwnd;
        clip->open_thread=current;
        return 0;
    }
    /* Like Wine's get_clipboard_info and get_clipboard_formats, metadata
     * queries need neither ownership nor an open clipboard. */
    switch (action) {
    case GUEST_CLIPBOARD_AVAILABLE: result[0]=get_format(clip,format)!=NULL; return 0;
    case GUEST_CLIPBOARD_COUNT: result[0]=clip->format_count; return 0;
    case GUEST_CLIPBOARD_VIEWER: result[0]=clip->viewer; return 0;
    case GUEST_CLIPBOARD_OWNER: result[0]=clip->owner; return 0;
    case GUEST_CLIPBOARD_OPEN_WINDOW: result[0]=clip->open_win; return 0;
    case GUEST_CLIPBOARD_SEQUENCE: result[0]=clip->seqno; return 0;
    }
    /* The consumer holds the clipboard open during WM_RENDERFORMAT.
     * Only the registered owner thread can supply that pending data. */
    bool rendering=false;
    if (action==GUEST_CLIPBOARD_SET && clip->rendering && format==CF_UNICODETEXT && has_delayed_text(clip->owner)) {
        struct window *owner=get_user_object(clip->owner,NTUSER_OBJ_WINDOW);
        rendering=owner && owner->handle==clip->owner && owner->thread==current;
    }
    if (clip->open_thread!=current && !rendering) return ERROR_CLIPBOARD_NOT_OPEN;
    if (action==GUEST_CLIPBOARD_ENUM) {
        struct list *ptr=list_head(&clip->formats);
        if (format) {
            while (ptr && LIST_ENTRY(ptr,struct clip_format,entry)->id!=format)
                ptr=list_next(&clip->formats,ptr);
            if (ptr) ptr=list_next(&clip->formats,ptr);
        }
        result[0]=ptr ? LIST_ENTRY(ptr,struct clip_format,entry)->id : 0;
        return 0;
    }
    if (action==GUEST_CLIPBOARD_CLOSE) {
        close_guest_clipboard();
        return 0;
    }
    if (action==GUEST_CLIPBOARD_EMPTY) {
        clip->rendering=0;
        free_clipboard_formats(clip);
        clip->owner=clip->open_win;
        clip->seqno++;
        return 0;
    }
    if (format!=CF_UNICODETEXT) return ERROR_NOT_SUPPORTED;
    struct clip_format *entry=get_format(clip,format);
    if (action==GUEST_CLIPBOARD_DELAY) {
        if (!clip->owner || clip->owner!=clip->open_win || clip->rendering) return ERROR_ACCESS_DENIED;
        struct window *owner=get_user_object(clip->owner,NTUSER_OBJ_WINDOW);
        if (!owner || owner->handle!=clip->owner || owner->thread!=current || owner->in_destroy)
            return ERROR_ACCESS_DENIED;
        if (!entry && !(entry=add_format(clip,format))) return ERROR_NOT_ENOUGH_MEMORY;
        free(entry->data);
        entry->data=NULL;
        entry->size=0;
        entry->seqno=++clip->seqno;
        result[0]=0;
        result[1]=entry->seqno;
        return 0;
    }
    if (action==GUEST_CLIPBOARD_SET) {
        if (!rendering && (!clip->owner || clip->owner!=clip->open_win || clip->rendering))
            return ERROR_ACCESS_DENIED;
        if (size<sizeof(WCHAR) || size%sizeof(WCHAR) || size>clipboard_capacity)
            return ERROR_INVALID_PARAMETER;
        const WCHAR *text=(const WCHAR *)clipboard_transfer;
        unsigned n=0;
        while (n<size/sizeof(WCHAR) && text[n]) n++;
        if (n==size/sizeof(WCHAR)) return ERROR_INVALID_DATA;
        size=(n+1)*sizeof(WCHAR);
        void *bytes=memdup(clipboard_transfer,size);
        if (!bytes) return ERROR_NOT_ENOUGH_MEMORY;
        if (!entry && !(entry=add_format(clip,format))) {
            free(bytes);
            return ERROR_NOT_ENOUGH_MEMORY;
        }
        free(entry->data);
        entry->data=bytes;
        entry->size=size;
        if (!rendering) entry->seqno=++clip->seqno;
        result[0]=entry->size;
        result[1]=entry->seqno;
        return 0;
    }
    if (action==GUEST_CLIPBOARD_RENDERED) {
        if (!clip->rendering) return ERROR_NOT_FOUND;
        clip->rendering=0;
    } else if (action==GUEST_CLIPBOARD_SIZE) {
        /* A zero size cannot be a valid, terminated CF_UNICODETEXT buffer.
         * Let the client request one render and refuse recursive reads. */
        if (entry && !entry->data && clip->owner && !clip->rendering) {
            clip->rendering=1;
            result[0]=0;
            result[1]=entry->seqno;
            return 0;
        }
    } else if (action!=GUEST_CLIPBOARD_GET) return ERROR_INVALID_PARAMETER;
    if (!entry || !entry->data) return ERROR_NOT_FOUND;
    if (action==GUEST_CLIPBOARD_GET && size<entry->size) return ERROR_INSUFFICIENT_BUFFER;
    result[0]=entry->size;
    result[1]=entry->seqno;
    result[2]=(uintptr_t)entry->data;
    return 0;
}
