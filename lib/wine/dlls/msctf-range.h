/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Plain Unicode store for transitory TSF contexts. Offsets and lengths are
 * UTF-16 code units, not code points. Wine supplies the range COM object. */
#include "wine-msctf-range.inc"

static Range *owned_range(Context *ctx,ITfRange *iface)
{
    if (!iface || (void *)iface->lpVtbl!=&rangevtbl) return NULL;
    Range *r=unsafe_impl_from_ITfRange(iface);
    return r->context==&ctx->ITfContext_iface ? r : NULL;
}

static DWORD adjust_position(DWORD position,TfGravity gravity,DWORD start,DWORD end,DWORD added)
{
    if (position<start) return position;
    if (position>end || (position==end && start!=end)) return position-(end-start)+added;
    return start+(gravity==TF_GRAVITY_FORWARD ? added : 0);
}

static HRESULT replace_text(Context *ctx,DWORD start,DWORD end,const WCHAR *text,DWORD size)
{
    if (start>end || end>ctx->length || (size && !text) ||
        size>LONG_MAX-(ctx->length-(end-start))) return E_INVALIDARG;
    DWORD length=ctx->length-(end-start)+size;
    if (length>ctx->capacity) {
        DWORD capacity=max(length,ctx->capacity<0x40000000 ? max(ctx->capacity*2,32) : length);
        WCHAR *buffer=ctx->text ? HeapReAlloc(GetProcessHeap(),0,ctx->text,capacity*sizeof(WCHAR)) :
                                  malloc(capacity*sizeof(WCHAR));
        if (!buffer) return E_OUTOFMEMORY;
        ctx->text=buffer;
        ctx->capacity=capacity;
    }
    if (end<ctx->length) memmove(ctx->text+start+size,ctx->text+end,(ctx->length-end)*sizeof(WCHAR));
    if (size) memcpy(ctx->text+start,text,size*sizeof(WCHAR));
    ctx->length=length;
    ctx->changed=TRUE;
    ctx->sel_start=adjust_position(ctx->sel_start,TF_GRAVITY_FORWARD,start,end,size);
    ctx->sel_end=adjust_position(ctx->sel_end,TF_GRAVITY_FORWARD,start,end,size);
    Range *r;
    LIST_FOR_EACH_ENTRY(r,&ctx->ranges,Range,entry) {
        r->anchorStart=adjust_position(r->anchorStart,r->gravityStart,start,end,size);
        r->anchorEnd=adjust_position(r->anchorEnd,r->gravityEnd,start,end,size);
        if (r->anchorStart>r->anchorEnd) r->anchorStart=r->anchorEnd;
    }
    return S_OK;
}

static HRESULT WINAPI range_read(ITfRangeACP *iface,TfEditCookie cookie,DWORD flags,WCHAR *text,ULONG count,ULONG *read)
{
    Range *r=impl_from_ITfRangeACP(iface);
    Context *ctx=impl_from_ITfContext(r->context);
    if (!can_read(ctx,cookie)) return TF_E_NOLOCK;
    if (!read || (!text && count) || (flags&~(TF_TF_MOVESTART|TF_TF_IGNOREEND))) return E_INVALIDARG;
    DWORD end=(flags&TF_TF_IGNOREEND) ? ctx->length : r->anchorEnd;
    *read=min(count,end-r->anchorStart);
    if (*read) memcpy(text,ctx->text+r->anchorStart,*read*sizeof(WCHAR));
    if (flags&TF_TF_MOVESTART) {
        r->anchorStart+=*read;
        if (r->anchorStart>r->anchorEnd) r->anchorEnd=r->anchorStart;
    }
    return S_OK;
}

static HRESULT WINAPI range_write(ITfRangeACP *iface,TfEditCookie cookie,DWORD flags,const WCHAR *text,LONG size)
{
    Range *r=impl_from_ITfRangeACP(iface);
    Context *ctx=impl_from_ITfContext(r->context);
    if (!can_write(ctx,cookie)) return TF_E_NOLOCK;
    if (size==-1 && text) size=lstrlenW(text);
    if (size<0 || (flags&~TF_ST_CORRECTION)) return E_INVALIDARG;
    DWORD start=r->anchorStart;
    HRESULT hr=replace_text(ctx,start,r->anchorEnd,text,size);
    if (SUCCEEDED(hr)) { r->anchorStart=start; r->anchorEnd=start+size; }
    return hr;
}

static HRESULT move_anchor(Range *r,TfEditCookie cookie,BOOL end,LONG requested,LONG *shifted,const TF_HALTCOND *halt)
{
    Context *ctx=impl_from_ITfContext(r->context);
    if (!can_read(ctx,cookie)) return TF_E_NOLOCK;
    if (!shifted) return E_INVALIDARG;
    DWORD *field=end ? &r->anchorEnd : &r->anchorStart;
    DWORD lo=end ? r->anchorStart : 0, hi=end ? ctx->length : r->anchorEnd;
    if (halt && halt->pHaltRange) {
        Range *other=owned_range(ctx,halt->pHaltRange);
        if (!other) return TF_E_NOTOWNEDRANGE;
        DWORD stop=halt->aHaltPos==TF_ANCHOR_END ? other->anchorEnd : other->anchorStart;
        if (requested>0 && stop>=*field) hi=min(stop,hi);
        if (requested<0 && stop<=*field) lo=max(stop,lo);
    }
    LONG target=(LONG)max((LONGLONG)lo,min((LONGLONG)hi,(LONGLONG)*field+requested));
    *shifted=target-(LONG)*field;
    *field=target;
    return S_OK;
}

static HRESULT WINAPI shift_start(ITfRangeACP *iface,TfEditCookie ec,LONG n,LONG *delta,const TF_HALTCOND *halt)
{ return move_anchor(impl_from_ITfRangeACP(iface),ec,FALSE,n,delta,halt); }
static HRESULT WINAPI shift_end(ITfRangeACP *iface,TfEditCookie ec,LONG n,LONG *delta,const TF_HALTCOND *halt)
{ return move_anchor(impl_from_ITfRangeACP(iface),ec,TRUE,n,delta,halt); }

static HRESULT anchor_distance(ITfRangeACP *iface,TfEditCookie ec,ITfRange *other,TfAnchor pos,BOOL end,LONG *out)
{
    Range *r=impl_from_ITfRangeACP(iface);
    Context *ctx=impl_from_ITfContext(r->context);
    if (!can_read(ctx,ec)) return TF_E_NOLOCK;
    if (!out || (pos!=TF_ANCHOR_END && pos!=TF_ANCHOR_START)) return E_INVALIDARG;
    Range *to=owned_range(ctx,other);
    if (!to) return TF_E_NOTOWNEDRANGE;
    *out=(LONG)(end ? r->anchorEnd : r->anchorStart)-(LONG)(pos==TF_ANCHOR_END ? to->anchorEnd : to->anchorStart);
    return S_OK;
}

static HRESULT WINAPI shift_start_to(ITfRangeACP *iface,TfEditCookie ec,ITfRange *other,TfAnchor pos)
{
    LONG d;
    HRESULT hr=anchor_distance(iface,ec,other,pos,FALSE,&d);
    if (FAILED(hr)) return hr;
    Range *r=impl_from_ITfRangeACP(iface);
    r->anchorStart-=d;
    r->anchorEnd=max(r->anchorEnd,r->anchorStart);
    return S_OK;
}

static HRESULT WINAPI shift_end_to(ITfRangeACP *iface,TfEditCookie ec,ITfRange *other,TfAnchor pos)
{
    LONG d;
    HRESULT hr=anchor_distance(iface,ec,other,pos,TRUE,&d);
    if (FAILED(hr)) return hr;
    Range *r=impl_from_ITfRangeACP(iface);
    r->anchorEnd-=d;
    r->anchorStart=min(r->anchorStart,r->anchorEnd);
    return S_OK;
}

static HRESULT WINAPI range_empty(ITfRangeACP *iface,TfEditCookie ec,BOOL *out)
{
    Range *r=impl_from_ITfRangeACP(iface);
    if (!out) return E_INVALIDARG;
    if (!can_read(impl_from_ITfContext(r->context),ec)) return TF_E_NOLOCK;
    *out=r->anchorStart==r->anchorEnd;
    return S_OK;
}

static HRESULT WINAPI range_collapse(ITfRangeACP *iface,TfEditCookie ec,TfAnchor pos)
{
    Range *r=impl_from_ITfRangeACP(iface);
    if (!can_read(impl_from_ITfContext(r->context),ec)) return TF_E_NOLOCK;
    if (pos==TF_ANCHOR_END) r->anchorStart=r->anchorEnd;
    else if (pos==TF_ANCHOR_START) r->anchorEnd=r->anchorStart;
    else return E_INVALIDARG;
    return S_OK;
}

static HRESULT WINAPI compare_start(ITfRangeACP *iface,TfEditCookie ec,ITfRange *other,TfAnchor pos,LONG *out)
{ return anchor_distance(iface,ec,other,pos,FALSE,out); }
static HRESULT WINAPI compare_end(ITfRangeACP *iface,TfEditCookie ec,ITfRange *other,TfAnchor pos,LONG *out)
{ return anchor_distance(iface,ec,other,pos,TRUE,out); }

static HRESULT WINAPI equal_start(ITfRangeACP *iface,TfEditCookie ec,ITfRange *other,TfAnchor pos,BOOL *out)
{
    LONG d;
    if (!out) return E_INVALIDARG;
    HRESULT hr=compare_start(iface,ec,other,pos,&d);
    if (SUCCEEDED(hr)) *out=d==0;
    return hr;
}
static HRESULT WINAPI equal_end(ITfRangeACP *iface,TfEditCookie ec,ITfRange *other,TfAnchor pos,BOOL *out)
{
    LONG d;
    if (!out) return E_INVALIDARG;
    HRESULT hr=compare_end(iface,ec,other,pos,&d);
    if (SUCCEEDED(hr)) *out=d==0;
    return hr;
}

static HRESULT WINAPI range_adjust(ITfRangeACP *iface,TfEditCookie ec,ULONG size,BOOL *out)
{
    Range *r=impl_from_ITfRangeACP(iface);
    Context *ctx=impl_from_ITfContext(r->context);
    if (!out) return E_INVALIDARG;
    if (!can_read(ctx,ec)) return TF_E_NOLOCK;
    *out=size<=LONG_MAX-(ctx->length-(r->anchorEnd-r->anchorStart));
    return S_OK;
}

static HRESULT WINAPI range_gravity(ITfRangeACP *iface,TfGravity *start,TfGravity *end)
{
    if (!start || !end) return E_INVALIDARG;
    Range *r=impl_from_ITfRangeACP(iface);
    *start=r->gravityStart;
    *end=r->gravityEnd;
    return S_OK;
}

static HRESULT WINAPI set_gravity(ITfRangeACP *iface,TfEditCookie ec,TfGravity start,TfGravity end)
{
    Range *r=impl_from_ITfRangeACP(iface);
    if (!can_read(impl_from_ITfContext(r->context),ec)) return TF_E_NOLOCK;
    if ((unsigned)start>1 || (unsigned)end>1) return E_INVALIDARG;
    r->gravityStart=start;
    r->gravityEnd=end;
    return S_OK;
}

static HRESULT WINAPI clone_range(ITfRangeACP *iface,ITfRange **out)
{
    if (!out) return E_INVALIDARG;
    Range *r=impl_from_ITfRangeACP(iface);
    HRESULT hr=Range_Constructor(r->context,r->anchorStart,r->anchorEnd,out);
    if (SUCCEEDED(hr)) {
        Range *copy=unsafe_impl_from_ITfRange(*out);
        copy->gravityStart=r->gravityStart;
        copy->gravityEnd=r->gravityEnd;
    }
    return hr;
}

static HRESULT WINAPI get_extent(ITfRangeACP *iface,LONG *start,LONG *size)
{
    Range *r=impl_from_ITfRangeACP(iface);
    if (!start || !size) return E_INVALIDARG;
    *start=r->anchorStart;
    *size=r->anchorEnd-r->anchorStart;
    return S_OK;
}

static HRESULT WINAPI set_extent(ITfRangeACP *iface,LONG start,LONG size)
{
    Range *r=impl_from_ITfRangeACP(iface);
    DWORD length=impl_from_ITfContext(r->context)->length;
    if (start<0 || size<0 || (DWORD)start>length || (DWORD)size>length-start) return E_INVALIDARG;
    r->anchorStart=start;
    r->anchorEnd=start+size;
    return S_OK;
}

static ITfRangeACPVtbl rangevtbl={
    Range_QueryInterface,Range_AddRef,Range_Release,range_read,range_write,Range_GetFormattedText,
    Range_GetEmbedded,Range_InsertEmbedded,shift_start,shift_end,shift_start_to,shift_end_to,
    Range_ShiftStartRegion,Range_ShiftEndRegion,range_empty,range_collapse,equal_start,equal_end,
    compare_start,compare_end,range_adjust,range_gravity,set_gravity,clone_range,Range_GetContext,
    get_extent,set_extent
};
