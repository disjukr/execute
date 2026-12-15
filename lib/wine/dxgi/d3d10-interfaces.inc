/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Alternate SDK interfaces embedded in the same COM objects as their D3D11
 * counterparts. They share the IUnknown identity and all lifetime accounting. */
#ifdef EXECUTE_ATLAS_DRAW
static const ID3D10DeviceVtbl d10_vtbl;
#define D10_DECLARE(T) static const ID3D10##T##Vtbl d10_##T##_vtbl
D10_DECLARE(Buffer);
D10_DECLARE(Texture2D);
D10_DECLARE(RenderTargetView);
D10_DECLARE(DepthStencilView);
D10_DECLARE(VertexShader);
D10_DECLARE(PixelShader);
D10_DECLARE(InputLayout);
D10_DECLARE(RasterizerState);
D10_DECLARE(DepthStencilState);
D10_DECLARE(BlendState);
D10_DECLARE(SamplerState);
#undef D10_DECLARE

#define D10_INIT(member,T) ((member).lpVtbl=&d10_##T##_vtbl)
#define D10_QUERY(member,T,base,id,output) do { \
    if (IsEqualGUID(id,&IID_ID3D10##T) || IsEqualGUID(id,&IID_ID3D10##base) || \
            IsEqualGUID(id,&IID_ID3D10DeviceChild)) { \
        ID3D10##T *child10=&(member); \
        child10->lpVtbl->AddRef(child10); \
        *(output)=child10; \
        return S_OK; \
    } \
} while (0)
#else
#define D10_INIT(member,T) ((void)0)
#define D10_QUERY(member,T,base,id,output) ((void)0)
#endif
