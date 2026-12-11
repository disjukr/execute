/* Preserve the existing registrations if the guest heap cannot grow. */
static HRESULT BindCtxImpl_ExpandTable(BindCtxImpl *context)
{
    HANDLE heap = GetProcessHeap();
    DWORD count = context->bindCtxTableSize;
    BindCtxObject *table;

    if (count > MAXDWORD / 2)
        return E_OUTOFMEMORY;
    count = count ? count * 2 : BINDCTX_FIRST_TABLE_SIZE;
    if (context->bindCtxTable)
        table = HeapReAlloc(heap, HEAP_ZERO_MEMORY, context->bindCtxTable, count * sizeof(*table));
    else
        table = HeapAlloc(heap, HEAP_ZERO_MEMORY, count * sizeof(*table));
    if (!table)
        return E_OUTOFMEMORY;
    context->bindCtxTable = table;
    context->bindCtxTableSize = count;
    return S_OK;
}
