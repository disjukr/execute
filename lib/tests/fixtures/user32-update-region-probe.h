/* Exercise the same update bands and handle semantics on both guest ABIs. */
static void check_update_regions(HWND hwnd)
{
    RECT current,client,whole={0,2,35,12},right_only={23,4,35,12};
    HRGN left=CreateRectRgn(-5,2,12,10),right=CreateRectRgnIndirect(&right_only);
    HRGN both=CreateRectRgn(0,0,0,0);
    if (!left || !right || !both || !ValidateRgn(hwnd,NULL) ||
        !InvalidateRgn(hwnd,both,TRUE) || GetUpdateRect(hwnd,NULL,FALSE)) ExitProcess(5301);
    if (InvalidateRgn(NULL,left,FALSE) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE ||
        ValidateRgn(NULL,left) || GetLastError()!=ERROR_INVALID_WINDOW_HANDLE) ExitProcess(5302);
    if (CombineRgn(both,left,right,RGN_OR)!=COMPLEXREGION ||
        !InvalidateRgn(hwnd,both,FALSE) || !GetUpdateRect(hwnd,&current,FALSE) ||
        !EqualRect(&current,&whole)) ExitProcess(5303);
    /* A bounding-box implementation leaves the gap dirty. */
    if (!ValidateRgn(hwnd,left) || !GetUpdateRect(hwnd,&current,FALSE) ||
        !EqualRect(&current,&right_only) || !ValidateRgn(hwnd,right) ||
        GetUpdateRect(hwnd,NULL,FALSE)) ExitProcess(5304);
    if (!InvalidateRgn(hwnd,both,TRUE) || !ValidateRgn(hwnd,both) ||
        GetUpdateRect(hwnd,NULL,FALSE)) ExitProcess(5305);
    if (!InvalidateRgn(hwnd,(HRGN)1,FALSE) || !GetClientRect(hwnd,&client) ||
        !GetUpdateRect(hwnd,&current,FALSE) || !EqualRect(&current,&client) ||
        !ValidateRgn(hwnd,(HRGN)1) || GetUpdateRect(hwnd,NULL,FALSE)) ExitProcess(5306);
    if (!DeleteObject(left) || !DeleteObject(right) || !DeleteObject(both)) ExitProcess(5307);
    SetLastError(ERROR_SUCCESS);
    if (!InvalidateRgn(hwnd,left,TRUE) || GetLastError()!=ERROR_INVALID_HANDLE ||
        GetUpdateRect(hwnd,NULL,FALSE)) ExitProcess(5308);
    if (!InvalidateRgn(hwnd,NULL,TRUE)) ExitProcess(5309);
}
