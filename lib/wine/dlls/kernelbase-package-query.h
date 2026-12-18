/* The request lives in the native host. Operation bit 8 selects 32-bit
 * pointers inside the caller's PACKAGE_ID and PACKAGE_INFO records. */
static LONG query_current_package(UINT32 operation,UINT32 flags,UINT32 *length,BYTE *buffer,UINT32 *count)
{
    if (!length || (*length && !buffer)) return ERROR_INVALID_PARAMETER;
    struct { BYTE *buffer; UINT32 capacity,flags,needed,count; } request={
        buffer,*length,flags,0,MAXDWORD
    };
    LONG status=GuiRequest(NULL,GUI_PACKAGE_GRAPH,operation,(unsigned *)&request);
    if (!status || status==ERROR_INSUFFICIENT_BUFFER) {
        *length=request.needed;
        if (count && request.count!=MAXDWORD) *count=request.count;
    }
    return status;
}
