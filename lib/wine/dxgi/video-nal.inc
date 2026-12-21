/* Build Annex B parameter sets for DXVA drivers that receive the parsed
 * picture parameters and the slice NALs as separate buffers.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct nal_writer {
    BYTE *data;
    UINT used,capacity;
    unsigned bits,partial,zeros;
    HRESULT hr;
};
static void nal_byte(struct nal_writer *w,BYTE value)
{
    if (FAILED(w->hr)) return;
    if (w->used==w->capacity) {
        if (w->capacity>UINT_MAX/2) { w->hr=E_OUTOFMEMORY; return; }
        UINT capacity=w->capacity ? 2*w->capacity : 128;
        BYTE *next=heap_alloc(capacity);
        if (!next) { w->hr=E_OUTOFMEMORY; return; }
        if (w->used) memcpy(next,w->data,w->used);
        heap_free(w->data);
        w->data=next;
        w->capacity=capacity;
    }
    w->data[w->used++]=value;
}
static void nal_start(struct nal_writer *w,BYTE header)
{
    nal_byte(w,0);
    nal_byte(w,0);
    nal_byte(w,0);
    nal_byte(w,1);
    nal_byte(w,header);
    w->zeros=0;
}
static void nal_bits(struct nal_writer *w,UINT width,UINT value)
{
    while (width) {
        w->partial=(w->partial<<1)|((value>>--width)&1);
        if (++w->bits<8) continue;
        if (w->zeros==2 && w->partial<=3) {
            nal_byte(w,3);
            w->zeros=0;
        }
        nal_byte(w,w->partial);
        w->zeros=w->partial ? 0 : w->zeros+1;
        w->bits=w->partial=0;
    }
}
static void nal_end(struct nal_writer *w)
{
    nal_bits(w,1,1);
    if (w->bits) nal_bits(w,8-w->bits,0);
}
static void nal_ue(struct nal_writer *w,UINT value)
{
    UINT n=0;
    for (UINT i=value+1;i>1;i>>=1) n++;
    nal_bits(w,n,0);
    nal_bits(w,n+1,value+1);
}
static void nal_se(struct nal_writer *w,int value)
{ nal_ue(w,value<=0 ? -2*value : 2*value-1); }

struct nal_reader {
    const BYTE *p,*end;
    BYTE byte;
    UINT left,zeros;
    BOOL failed;
};
static UINT nal_read(struct nal_reader *r,UINT count)
{
    UINT v=0;
    while (count--) {
        if (!r->left) {
            if (r->zeros==2 && r->p<r->end && *r->p==3) {
                r->p++;
                r->zeros=0;
            }
            if (r->p==r->end) { r->failed=TRUE; return 0; }
            r->byte=*r->p++;
            r->zeros=r->byte ? 0 : r->zeros+1;
            r->left=8;
        }
        v=(v<<1)|((r->byte>>--r->left)&1);
    }
    return v;
}
static UINT nal_read_ue(struct nal_reader *r)
{
    UINT n=0;
    while (!nal_read(r,1)) {
        if (r->failed || ++n>31) { r->failed=TRUE; return 0; }
    }
    return ((1u<<n)-1)+nal_read(r,n);
}
static const BYTE *nal_first(const BYTE *data,UINT length)
{
    UINT n=0;
    while (n<length && !data[n]) n++;
    if (n<2 || n+1>=length || data[n]!=1) return NULL;
    return data+n+1;
}
static HRESULT nal_submit(struct nal_writer *w,const struct video_request *r)
{
    HRESULT hr=w->hr;
    if (SUCCEEDED(hr)) {
        struct video_request q=*r;
        if (w->used>UINT_MAX-q.length) hr=E_OUTOFMEMORY;
        else if (w->used) {
            q.length+=w->used;
            if (!(q.data=heap_alloc(q.length))) hr=E_OUTOFMEMORY;
            else {
                memcpy(q.data,w->data,w->used);
                memcpy((BYTE *)q.data+w->used,r->data,r->length);
                hr=video_request(VIDEO_DECODE,&q) ? S_OK : E_FAIL;
                heap_free(q.data);
            }
        } else hr=video_request(VIDEO_DECODE,&q) ? S_OK : E_FAIL;
    }
    heap_free(w->data);
    return hr;
}
