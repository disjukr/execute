/* ID2D1SpriteBatch's C vtable is missing from the MinGW d2d1_3.h.
 * Use the ABI from Wine d2d1_3.idl with its pinned sprite storage code. */
typedef struct ID2D1SpriteBatch ID2D1SpriteBatch;
struct ID2D1SpriteBatchVtbl {
    HRESULT (WINAPI *QueryInterface)(ID2D1SpriteBatch *,REFIID,void **);
    ULONG (WINAPI *AddRef)(ID2D1SpriteBatch *);
    ULONG (WINAPI *Release)(ID2D1SpriteBatch *);
    void (WINAPI *GetFactory)(ID2D1SpriteBatch *,ID2D1Factory **);
    HRESULT (WINAPI *AddSprites)(ID2D1SpriteBatch *,UINT32,const D2D1_RECT_F *,const D2D1_RECT_U *,
        const D2D1_COLOR_F *,const D2D1_MATRIX_3X2_F *,UINT32,UINT32,UINT32,UINT32);
    HRESULT (WINAPI *SetSprites)(ID2D1SpriteBatch *,UINT32,UINT32,const D2D1_RECT_F *,const D2D1_RECT_U *,
        const D2D1_COLOR_F *,const D2D1_MATRIX_3X2_F *,UINT32,UINT32,UINT32,UINT32);
    HRESULT (WINAPI *GetSprites)(ID2D1SpriteBatch *,UINT32,UINT32,D2D1_RECT_F *,D2D1_RECT_U *,
        D2D1_COLOR_F *,D2D1_MATRIX_3X2_F *);
    UINT32 (WINAPI *GetSpriteCount)(ID2D1SpriteBatch *);
    void (WINAPI *Clear)(ID2D1SpriteBatch *);
};
struct ID2D1SpriteBatch { const struct ID2D1SpriteBatchVtbl *lpVtbl; };
static const GUID IID_ID2D1SpriteBatch={0x4dc583bf,0x3a10,0x438a,{0x87,0x22,0xe9,0x76,0x52,0x24,0xf1,0xf1}};
#define ID2D1SpriteBatch_AddRef(i) (i)->lpVtbl->AddRef(i)
#define TRACE(...)
#define WARN(...)
#define free(p) dispose(p)
#define calloc(n,s) allocate((n)*(s))
#define realloc(p,s) ((p) ? HeapReAlloc(GetProcessHeap(),0,(p),(s)) : allocate(s))
#include "wine-sprite-batch.inc"
#undef realloc
#undef calloc
#undef free
#undef WARN
#undef TRACE
#undef ID2D1SpriteBatch_AddRef

enum { D2D_SPRITES_SLOT=106-sizeof(ID2D1DeviceContextVtbl)/sizeof(void *) };
static HRESULT WINAPI make_sprites(ID2D1DeviceContext *i,ID2D1SpriteBatch **out)
{
    struct d2d_sprite_batch *batch;
    ID2D1Factory *factory=NULL;
    if (!out) return E_INVALIDARG;
    *out=NULL;
    context_factory((ID2D1Resource *)i,&factory);
    if (!factory) return D2DERR_WRONG_STATE;
    HRESULT hr=d2d_sprite_batch_create(factory,&batch);
    IUnknown_Release((IUnknown *)factory);
    if (SUCCEEDED(hr)) *out=&batch->ID2D1SpriteBatch_iface;
    return hr;
}
static void WINAPI draw_sprites(ID2D1DeviceContext *i,ID2D1SpriteBatch *sprites,UINT32 start,UINT32 count,
        ID2D1Bitmap *bitmap,D2D1_BITMAP_INTERPOLATION_MODE mode,UINT options)
{
    struct context *c=(struct context *)i;
    if (!sprites || sprites->lpVtbl!=&d2d_sprite_batch_vtbl || !bitmap) { c->error=E_INVALIDARG;return; }
    struct d2d_sprite_batch *batch=impl_from_ID2D1SpriteBatch(sprites);
    if (start>batch->sprite_count || count>batch->sprite_count-start) { c->error=E_INVALIDARG;return; }
    for (UINT k=0;k<count && SUCCEEDED(c->error);k++) {
        const struct d2d_sprite *s=&batch->sprites[start+k];
        D2D1_RECT_F dest=s->dest,src={s->source.left,s->source.top,s->source.right,s->source.bottom};
        const D2D1_MATRIX_3X2_F *m=&s->transform;
        if (m->_12 || m->_21) { c->error=E_NOTIMPL;return; }
        dest.left=dest.left*m->_11+m->_31;
        dest.right=dest.right*m->_11+m->_31;
        dest.top=dest.top*m->_22+m->_32;
        dest.bottom=dest.bottom*m->_22+m->_32;
        draw_bitmap((ID2D1RenderTarget *)i,bitmap,&dest,s->color.a,mode,
            s->source.right==UINT_MAX && s->source.bottom==UINT_MAX ? NULL : &src);
    }
}
