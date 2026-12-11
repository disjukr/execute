/* Touch panning is produced by trusted browser input. Wine's current
 * gesture entry points have no input producer. */
BOOL WINAPI SetGestureConfig(HWND hwnd,DWORD reserved,UINT count,PGESTURECONFIG config,UINT size)
{
    if (reserved || count!=1 || !config || size!=sizeof(*config) ||
        (config->dwWant&config->dwBlock)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const DWORD directions=GC_PAN_WITH_SINGLE_FINGER_HORIZONTALLY|GC_PAN_WITH_SINGLE_FINGER_VERTICALLY;
    if (config->dwID!=GID_PAN || (config->dwWant&~(GC_PAN|directions)) ||
        (config->dwBlock&~(GC_PAN|directions|GC_PAN_WITH_GUTTER|GC_PAN_WITH_INERTIA)) ||
        (config->dwWant && (!(config->dwWant&GC_PAN) || !(config->dwWant&directions)))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    unsigned flags=config->dwWant&directions;
    const unsigned error=GuiRequest(hwnd,GUI_WINDOW_GESTURE,GESTURE_CONFIGURE,&flags);
    if (error) SetLastError(error);
    return !error;
}

BOOL WINAPI GetGestureInfo(HGESTUREINFO handle,PGESTUREINFO info)
{
    if (!info || info->cbSize!=sizeof(*info)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!(UINT_PTR)handle || (UINT_PTR)handle>UINT32_MAX) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    unsigned record[6];
    const unsigned error=GuiRequest((HWND)handle,GUI_WINDOW_GESTURE,GESTURE_READ,record);
    if (error) {
        SetLastError(error);
        return FALSE;
    }
    info->dwFlags=record[0];
    info->dwID=record[1];
    info->hwndTarget=(HWND)(UINT_PTR)record[2];
    info->ptsLocation.x=(SHORT)LOWORD(record[3]);
    info->ptsLocation.y=(SHORT)HIWORD(record[3]);
    info->dwInstanceID=record[4];
    info->dwSequenceID=record[5];
    info->ullArguments=0; /* Single contact, no span or inertia. */
    info->cbExtraArgs=0;
    return TRUE;
}

BOOL WINAPI CloseGestureInfoHandle(HGESTUREINFO handle)
{
    unsigned error=ERROR_INVALID_HANDLE;
    if ((UINT_PTR)handle && (UINT_PTR)handle<=UINT32_MAX)
        error=GuiRequest((HWND)handle,GUI_WINDOW_GESTURE,GESTURE_CLOSE,NULL);
    if (error) SetLastError(error);
    return !error;
}
