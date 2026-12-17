/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#include "windows-graphics-probe.h"
#include <d3d11.h>
#include <d3d11_4.h>
#include <dxgi1_2.h>
#ifdef PROBE_D2D_TEXT
#undef DrawText
#include <d2d1_1.h>
#include <dwrite.h>

#ifdef PROBE_BROWSER
#include <dwrite_3.h>
#include <winstring.h>
#include <roapi.h>

static IUnknown *composition_factory(const WCHAR *type, REFIID iid)
{
    HSTRING name;
    IUnknown *factory=NULL;
    if (FAILED(WindowsCreateString(type,lstrlenW(type),&name))) ExitProcess(220);
    HRESULT hr=RoGetActivationFactory(name,iid,(void **)&factory);
    WindowsDeleteString(name);
    if (FAILED(hr)) ExitProcess(hr);
    return factory;
}

struct batch_receiver { const void *const *methods; ULONG refs,calls; };
static ULONG WINAPI batch_add(struct batch_receiver *self) { return ++self->refs; }
static ULONG WINAPI batch_release(struct batch_receiver *self) { return --self->refs; }
static HRESULT WINAPI batch_invoke(struct batch_receiver *self,IUnknown *sender,IUnknown *args)
{
    if (!sender || !args) ExitProcess(190);
    self->calls++;
    return S_OK;
}
static void check_composition_interop(ID3D11Device *gpu,IUnknown *drawing)
{
    static const IID statics={0xf7b7a86e,0x6416,0x49e5,{0x8d,0xdf,0xaf,0xe9,0x49,0xe2,0x05,0x62}};
    static const IID factory_id={0x22118adf,0x23f1,0x4801,{0xbc,0xfa,0x66,0xcb,0xf4,0x8c,0xc5,0x1b}};
    static const IID partner_id={0xd14b6158,0xc3fa,0x4bce,{0x9c,0x1f,0xb6,0x1d,0x86,0x65,0xea,0xb0}};
    static const IID compositor={0xb403ca50,0x7f8c,0x4e83,{0x98,0x5f,0xcc,0x45,6,0,0x36,0xd8}};
    static const IID unknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    typedef HRESULT (WINAPI *get_fn)(IUnknown *,IUnknown **);
    typedef HRESULT (WINAPI *bool_fn)(IUnknown *,BOOLEAN *);
    typedef HRESULT (WINAPI *create_fn)(IUnknown *,IUnknown *,IUnknown *,REFIID,IUnknown **);
    typedef HRESULT (WINAPI *commit_fn)(IUnknown *);
#define COMP_METHOD(obj,slot,type) ((type)((const void *const *)(obj)->lpVtbl)[slot])
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) ExitProcess(221);
    static const IID keyboard_id={0x3a3f9b56,0x6798,0x4bbc,{0x83,0x3e,0x0f,0x34,0xb1,0x7c,0x65,0xff}};
    static const WCHAR keyboard_class[]=L"Windows.Devices.Input.KeyboardCapabilities";
    HSTRING keyboard_name;
    IInspectable *keyboard;
    IUnknown *capabilities;
    typedef HRESULT (WINAPI *present_fn)(IUnknown *,INT32 *);
    INT32 present=0;
    if (FAILED(WindowsCreateString(keyboard_class,ARRAYSIZE(keyboard_class)-1,&keyboard_name)) ||
        FAILED(RoActivateInstance(keyboard_name,&keyboard)) ||
        FAILED(IInspectable_QueryInterface(keyboard,&keyboard_id,(void **)&capabilities)) ||
        COMP_METHOD(capabilities,6,present_fn)(capabilities,NULL)!=E_POINTER ||
        FAILED(COMP_METHOD(capabilities,6,present_fn)(capabilities,&present)) || present!=1)
        ExitProcess(225);
    IUnknown_Release(capabilities);
    IInspectable_Release(keyboard);
    WindowsDeleteString(keyboard_name);
    static const IID param_factory={0xb3d9f276,0xaba3,0x4724,{0xac,0xf3,0xd0,0x39,0x74,0x64,0xdb,0x1c}};
    static const IID source_id={0x2d8f9ddc,0x4339,0x4eb9,{0x92,0x16,0xf9,0xde,0xb7,0x56,0x58,0xa2}};
    typedef HRESULT (WINAPI *param_fn)(IUnknown *,HSTRING,IUnknown **);
    typedef HRESULT (WINAPI *name_fn)(IUnknown *,HSTRING *);
    IUnknown *parameters=composition_factory(L"Windows.UI.Composition.CompositionEffectSourceParameter",&param_factory);
    IUnknown *parameter,*source;
    HSTRING key,copy;
    INT32 order;
    if (FAILED(WindowsCreateString(L"Backdrop",8,&key)) ||
        FAILED(COMP_METHOD(parameters,6,param_fn)(parameters,key,&parameter)) ||
        FAILED(IUnknown_QueryInterface(parameter,&source_id,(void **)&source)) ||
        FAILED(COMP_METHOD(parameter,6,name_fn)(parameter,&copy)) ||
        FAILED(WindowsCompareStringOrdinal(key,copy,&order)) || order) ExitProcess(240);
    WindowsDeleteString(copy);
    WindowsDeleteString(key);
    IUnknown_Release(source);
    IUnknown_Release(parameter);
    IUnknown_Release(parameters);
    IUnknown *caps,*factory=composition_factory(L"Windows.UI.Composition.CompositionCapabilities",&statics);
    BOOLEAN supported=0;
    if (FAILED(COMP_METHOD(factory,6,get_fn)(factory,&caps)) ||
        FAILED(COMP_METHOD(caps,6,bool_fn)(caps,&supported)) || !supported) ExitProcess(222);
    IUnknown_Release(caps);
    IUnknown_Release(factory);
    static const IID context_statics={0x97473389,0x5b37,0x5c96,{0x9c,0x2b,0x0f,0xd2,0x9d,0x43,0xa6,0xc1}};
    static const IID context_id={0xbb5cfacd,0x5bd8,0x59d0,{0xa5,0x9e,0x1c,0x17,0xa4,0xd6,0xd2,0x43}};
    typedef HRESULT (WINAPI *context_fn)(IUnknown *,IUnknown *,INT,IUnknown **);
    factory=composition_factory(L"Windows.UI.UIContext",&context_statics);
    IUnknown *context,*check;
    if (COMP_METHOD(factory,7,context_fn)(factory,NULL,0,&context)!=E_INVALIDARG ||
        FAILED(COMP_METHOD(factory,7,context_fn)(factory,factory,0,&context)) ||
        FAILED(IUnknown_QueryInterface(context,&context_id,(void **)&check)) || check!=context) ExitProcess(233);
    IUnknown_Release(check);
    IUnknown_Release(context);
    IUnknown_Release(factory);
    factory=composition_factory(L"Windows.UI.Composition.Compositor",&factory_id);
    IUnknown *device,*projection,*identity,*other,*curve;
    if (FAILED(COMP_METHOD(factory,6,create_fn)(factory,NULL,NULL,&partner_id,&device))) ExitProcess(223);
    IUnknown_Release(factory);
    if (FAILED(IUnknown_QueryInterface(device,&compositor,(void **)&projection)) ||
        FAILED(IUnknown_QueryInterface(device,&unknown,(void **)&identity))) ExitProcess(224);
    static const IID brush_base={0xab0d7608,0x30c0,0x40e9,{0xb5,0x68,0xb6,0x0a,0x6b,0xd1,0xfb,0x46}};
    static const IID object_id={0xbcb4ad45,0x7609,0x4550,{0x93,0x4f,0x16,0x00,0x2a,0x68,0xfd,0xed}};
    typedef HRESULT (WINAPI *create_color_fn)(IUnknown *,UINT32,IUnknown **);
    typedef HRESULT (WINAPI *read_color_fn)(IUnknown *,UINT32 *);
    typedef HRESULT (WINAPI *write_color_fn)(IUnknown *,UINT32);
    IUnknown *brush,*base,*object,*owner;
    UINT32 color;
    if (FAILED(COMP_METHOD(projection,8,create_color_fn)(projection,0x12345678,&brush)) ||
        FAILED(IUnknown_QueryInterface(brush,&brush_base,(void **)&base)) ||
        FAILED(IUnknown_QueryInterface(base,&object_id,(void **)&object)) ||
        FAILED(COMP_METHOD(object,6,get_fn)(object,&owner)) || owner!=projection ||
        FAILED(COMP_METHOD(brush,6,read_color_fn)(brush,&color)) || color!=0x12345678 ||
        FAILED(COMP_METHOD(brush,7,write_color_fn)(brush,0x87654321)) ||
        FAILED(COMP_METHOD(brush,6,read_color_fn)(brush,&color)) || color!=0x87654321) ExitProcess(234);
    typedef HRESULT (WINAPI *insert_fn)(IUnknown *,HSTRING,FLOAT);
    typedef HRESULT (WINAPI *try_fn)(IUnknown *,HSTRING,FLOAT *,INT32 *);
    IUnknown *properties,*again;
    FLOAT scalar;
    INT32 status;
    if (FAILED(WindowsCreateString(L"Opacity",7,&key)) ||
        FAILED(COMP_METHOD(object,8,get_fn)(object,&properties)) ||
        FAILED(COMP_METHOD(properties,18,try_fn)(properties,key,&scalar,&status)) || status!=2 ||
        FAILED(COMP_METHOD(properties,10,insert_fn)(properties,key,0.75f)) ||
        FAILED(COMP_METHOD(object,8,get_fn)(object,&again)) || properties!=again ||
        FAILED(COMP_METHOD(again,18,try_fn)(again,key,&scalar,&status)) || status || scalar!=0.75f)
        ExitProcess(241);
    WindowsDeleteString(key);
    IUnknown_Release(properties);
    IUnknown_Release(again);
    IUnknown_Release(owner);
    IUnknown_Release(object);
    IUnknown_Release(base);
    IUnknown_Release(brush);
    static const IID compositor4={0xae47e78a,0x7910,0x4425,{0xa4,0x82,0xa0,0x5b,0x75,0x8a,0xdc,0xe9}};
    typedef HRESULT (WINAPI *stop_fn)(IUnknown *,FLOAT,UINT32,IUnknown **);
    typedef HRESULT (WINAPI *stop_offset_fn)(IUnknown *,FLOAT *);
    IUnknown *four,*stop;
    FLOAT stop_offset;
    if (FAILED(IUnknown_QueryInterface(projection,&compositor4,(void **)&four)) ||
        FAILED(COMP_METHOD(four,7,stop_fn)(four,0.25f,0x76543210,&stop)) ||
        FAILED(COMP_METHOD(stop,6,read_color_fn)(stop,&color)) || color!=0x76543210 ||
        FAILED(COMP_METHOD(stop,8,stop_offset_fn)(stop,&stop_offset)) || stop_offset!=0.25f ||
        IUnknown_QueryInterface(stop,&brush_base,(void **)&base)!=E_NOINTERFACE) ExitProcess(236);
    static const IID compositor2={0x735081dc,0x5e24,0x45da,{0xa3,0x8f,0xe3,0x2c,0xc3,0x49,0xa9,0xa0}};
    {
        static const IID gradient_id={0x1d9709e0,0xffc6,0x4c0e,{0xa9,0xab,0x34,0x14,0x4d,0x4c,0x90,0x98}};
        typedef HRESULT (WINAPI *input_fn)(IUnknown *,IUnknown *);
        typedef HRESULT (WINAPI *item_fn)(IUnknown *,UINT,IUnknown **);
        IUnknown *two,*linear,*gradient,*stops,*first,*grid,*masked,*input,*target;
        if (FAILED(IUnknown_QueryInterface(projection,&compositor2,(void **)&two)) ||
            FAILED(COMP_METHOD(four,8,get_fn)(four,&linear)) ||
            FAILED(IUnknown_QueryInterface(linear,&gradient_id,(void **)&gradient)) ||
            FAILED(COMP_METHOD(gradient,10,get_fn)(gradient,&stops)) ||
            FAILED(COMP_METHOD(stops,13,input_fn)(stops,stop)) ||
            FAILED(COMP_METHOD(stops,6,item_fn)(stops,0,&first)) || first!=stop ||
            FAILED(COMP_METHOD(two,13,get_fn)(two,&masked)) ||
            FAILED(COMP_METHOD(two,14,get_fn)(two,&grid)) ||
            FAILED(IUnknown_QueryInterface(linear,&brush_base,(void **)&input)) ||
            FAILED(COMP_METHOD(grid,21,input_fn)(grid,input)) ||
            FAILED(COMP_METHOD(masked,7,input_fn)(masked,input)) ||
            FAILED(COMP_METHOD(masked,6,get_fn)(masked,&target)) || target!=input) ExitProcess(186);
        IUnknown_Release(target);
        IUnknown_Release(input);
        IUnknown_Release(grid);
        IUnknown_Release(masked);
        IUnknown_Release(first);
        IUnknown_Release(stops);
        IUnknown_Release(gradient);
        IUnknown_Release(linear);
        IUnknown_Release(two);
    }
    IUnknown_Release(stop);
    IUnknown_Release(four);
    static const IID native={0x25297d5c,0x3ad4,0x4c9c,{0xb5,0xcf,0xe3,0x6a,0x38,0x51,0x23,0x30}};
    static const IID graphics_id={0xa116ff71,0xf8bf,0x4c8a,{0x9c,0x98,0x70,0x77,0x9a,0x32,0xa9,0xc8}};
    typedef HRESULT (WINAPI *graphics_fn)(IUnknown *,IUnknown *,IUnknown **);
    static const IID partner_factory={0x9c87de30,0x0ec3,0x4db5,{0x89,0x74,0x83,0x6d,0x33,0x2e,0x53,0x79}};
    typedef HRESULT (WINAPI *surface_fn)(IUnknown *,UINT,UINT,DXGI_FORMAT,DXGI_ALPHA_MODE,BOOLEAN,IUnknown **);
    IUnknown *surfaces,*extended,*mask;
    if (FAILED(COMP_METHOD(device,7,graphics_fn)(device,drawing,&surfaces)) ||
        FAILED(IUnknown_QueryInterface(surfaces,&partner_factory,(void **)&extended)) ||
        FAILED(COMP_METHOD(extended,7,surface_fn)(extended,23,13,DXGI_FORMAT_A8_UNORM,
                                                  DXGI_ALPHA_MODE_PREMULTIPLIED,FALSE,&mask))) ExitProcess(237);
    static const IID draw_id={0xe8f7fe7a,0x191c,0x466d,{0xad,0x95,0x97,0x56,0x78,0xbd,0xa9,0x98}};
    typedef HRESULT (WINAPI *gutters_fn)(IUnknown *,const RECT *,REFIID,ID2D1RenderTarget **,POINT *,UINT *);
    typedef HRESULT (WINAPI *finish_fn)(IUnknown *);
    typedef HRESULT (WINAPI *valid_fn)(IUnknown *,BOOL *);
    BOOL valid=TRUE;
    if (FAILED(COMP_METHOD(mask,10,valid_fn)(mask,&valid)) || valid) ExitProcess(192);
    for (UINT pass=0;pass<2;pass++) {
        RECT update={pass*2,pass*3,23,13};
        POINT origin;
        UINT gutters=~0u;
        ID2D1RenderTarget *rt;
        if (FAILED(COMP_METHOD(mask,8,gutters_fn)(mask,&update,&draw_id,&rt,&origin,&gutters)) ||
            gutters || origin.x!=update.left || origin.y!=update.top) ExitProcess(184);
        D2D1_COLOR_F paint={1,1,1,pass ? 0.5f : 1.0f};
        ID2D1RenderTarget_Clear(rt,&paint);
        IUnknown_Release((IUnknown *)rt);
        if (FAILED(COMP_METHOD(mask,4,finish_fn)(mask)) ||
            FAILED(COMP_METHOD(mask,10,valid_fn)(mask,&valid)) || !valid ||
            COMP_METHOD(mask,4,finish_fn)(mask)!=(HRESULT)0x88980802) ExitProcess(185);
    }
    {
        static const IID dxgi_id={0xcafcb56c,0x6ac3,0x4889,{0xbf,0x47,0x9e,0x23,0xbb,0xd2,0x60,0xec}};
        static const IID tex_id={0x6f15aaf2,0xd208,0x4e89,{0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
        typedef HRESULT (WINAPI *update_fn)(IUnknown *,const RECT *,REFIID,IUnknown **,POINT *,UINT *);
        IUnknown *view,*texture,*alias;
        POINT origin;
        RECT dirty={4,3,12,10};
        UINT gutters;
        if (FAILED(COMP_METHOD(mask,8,update_fn)(mask,&dirty,&dxgi_id,&view,&origin,&gutters)) ||
            origin.x!=4 || origin.y!=3 || gutters ||
            FAILED(IUnknown_QueryInterface(view,&tex_id,(void **)&alias)) ||
            FAILED(COMP_METHOD(mask,4,finish_fn)(mask)) ||
            FAILED(COMP_METHOD(mask,8,update_fn)(mask,NULL,&tex_id,&texture,&origin,&gutters)) ||
            texture!=alias || FAILED(COMP_METHOD(mask,4,finish_fn)(mask))) ExitProcess(187);
        IUnknown_Release(texture);
        IUnknown_Release(alias);
        IUnknown_Release(view);
    }
    /* Private surfaces must not consume the 128 shared atlas slots. */
    {
        IUnknown *tiles[129];
        RECT full={0,0,1,1};
        for (UINT i=0;i<ARRAYSIZE(tiles);i++) {
            ID2D1RenderTarget *rt;
            POINT origin;
            UINT gutters;
            if (FAILED(COMP_METHOD(extended,7,surface_fn)(extended,1,1,DXGI_FORMAT_A8_UNORM,
                    DXGI_ALPHA_MODE_PREMULTIPLIED,FALSE,&tiles[i])) ||
                FAILED(COMP_METHOD(tiles[i],8,gutters_fn)(tiles[i],&full,&draw_id,&rt,&origin,&gutters)))
                ExitProcess(193);
            IUnknown_Release((IUnknown *)rt);
            if (FAILED(COMP_METHOD(tiles[i],4,finish_fn)(tiles[i]))) ExitProcess(194);
        }
        for (UINT i=0;i<ARRAYSIZE(tiles);i++) IUnknown_Release(tiles[i]);
    }
    static const IID private_compositor={0x509eab63,0x6a73,0x4493,{0xb7,0xfe,0x80,0,0x6d,0xf8,0x79,0xc2}};
    static const IID brush_transform={0xd27174d5,0x64f5,0x4692,{0x9d,0xc7,0x71,0xb6,0x1d,0x7e,0x58,0x80}};
    IUnknown *priv,*wrapped,*paint,*transform,*roundtrip;
    if (FAILED(IUnknown_QueryInterface(projection,&private_compositor,(void **)&priv)) ||
        FAILED(COMP_METHOD(priv,6,graphics_fn)(priv,mask,&wrapped)) ||
        FAILED(COMP_METHOD(projection,24,graphics_fn)(projection,wrapped,&paint))) ExitProcess(238);
    IUnknown_Release(priv);
    IUnknown_Release(mask);
    IUnknown_Release(wrapped);
    if (FAILED(COMP_METHOD(paint,12,get_fn)(paint,&roundtrip)) || roundtrip!=wrapped ||
        FAILED(IUnknown_QueryInterface(paint,&brush_transform,(void **)&transform))) ExitProcess(239);
    IUnknown_Release(roundtrip);
    IUnknown_Release(transform);
    IUnknown_Release(paint);
    IUnknown_Release(extended);
    IUnknown_Release(surfaces);
    IUnknown *bridge,*graphics,*rendering,*returned;
    if (FAILED(IUnknown_QueryInterface(projection,&native,(void **)&bridge)) ||
        FAILED(COMP_METHOD(bridge,5,graphics_fn)(bridge,(IUnknown *)gpu,&graphics)) ||
        FAILED(IUnknown_QueryInterface(graphics,&graphics_id,(void **)&rendering))) ExitProcess(229);
    IUnknown_Release(bridge);
    IUnknown_Release(graphics);
    if (FAILED(COMP_METHOD(rendering,3,get_fn)(rendering,&returned)) || returned!=(IUnknown *)gpu) ExitProcess(230);
    IUnknown_Release(returned);
    IUnknown_Release(rendering);
    static const IID visual_id={0x117e202d,0xa859,0x4c89,{0x87,0x3b,0xc2,0xaa,0x56,0x67,0x88,0xe3}};
    struct xy { float x,y; } extent={320,500},size;
    struct xyz { float x,y,z; } offset;
    typedef HRESULT (WINAPI *scalar_fn)(IUnknown *,FLOAT);
    typedef HRESULT (WINAPI *read_scalar_fn)(IUnknown *,FLOAT *);
    typedef HRESULT (WINAPI *size_fn)(IUnknown *,struct xy);
    typedef HRESULT (WINAPI *read_size_fn)(IUnknown *,struct xy *);
    typedef HRESULT (WINAPI *offset_fn)(IUnknown *,struct xyz *);
    IUnknown *visual,*winrt;
    if (FAILED(COMP_METHOD(device,6,get_fn)(device,&visual)) ||
        FAILED(IUnknown_QueryInterface(visual,&visual_id,(void **)&winrt)) ||
        FAILED(COMP_METHOD(visual,4,scalar_fn)(visual,17.5f))) ExitProcess(231);
    IUnknown_Release(visual);
    FLOAT opacity;
    if (FAILED(COMP_METHOD(winrt,20,offset_fn)(winrt,&offset)) || offset.x!=17.5f ||
        FAILED(COMP_METHOD(winrt,36,size_fn)(winrt,extent)) ||
        FAILED(COMP_METHOD(winrt,35,read_size_fn)(winrt,&size)) || size.x!=320 || size.y!=500 ||
        FAILED(COMP_METHOD(winrt,23,scalar_fn)(winrt,0.5f)) ||
        FAILED(COMP_METHOD(winrt,22,read_scalar_fn)(winrt,&opacity)) || opacity!=0.5f) ExitProcess(232);
    if (FAILED(IUnknown_QueryInterface(winrt,&object_id,(void **)&object)) ||
        FAILED(COMP_METHOD(object,6,get_fn)(object,&owner)) || owner!=projection ||
        FAILED(COMP_METHOD(object,8,get_fn)(object,&properties)) ||
        FAILED(COMP_METHOD(object,8,get_fn)(object,&again)) || properties!=again) ExitProcess(242);
    IUnknown_Release(again);
    IUnknown_Release(properties);
    IUnknown_Release(owner);
    IUnknown_Release(object);
    typedef HRESULT (WINAPI *child_fn)(IUnknown *,IUnknown *);
    IUnknown *parent,*children,*actual;
    UINT32 child_count;
    if (FAILED(COMP_METHOD(projection,9,get_fn)(projection,&parent)) ||
        FAILED(COMP_METHOD(parent,6,get_fn)(parent,&children)) ||
        FAILED(COMP_METHOD(children,9,child_fn)(children,winrt)) ||
        FAILED(COMP_METHOD(children,6,read_color_fn)(children,&child_count)) || child_count!=1 ||
        FAILED(COMP_METHOD(winrt,26,get_fn)(winrt,&actual)) || actual!=parent) ExitProcess(245);
    IUnknown_Release(actual);
    if (FAILED(COMP_METHOD(children,11,child_fn)(children,winrt)) ||
        FAILED(COMP_METHOD(winrt,26,get_fn)(winrt,&actual)) || actual) ExitProcess(246);
    static const IID compositor5={0x48ea31ad,0x7fcd,0x4076,{0xa7,0x9c,0x90,0xcc,0x4b,0x85,0x2c,0x9b}};
    static const IID shape_type={0xb47ce2f7,0x9a88,0x42c4,{0x9e,0x87,0x2e,0x50,0xc,0xa8,0x68,0x8c}};
    IUnknown *five,*shape_visual,*shapes,*sprite,*shape;
    if (FAILED(IUnknown_QueryInterface(projection,&compositor5,(void **)&five)) ||
        FAILED(COMP_METHOD(five,21,get_fn)(five,&shape_visual)) ||
        FAILED(COMP_METHOD(shape_visual,6,get_fn)(shape_visual,&shapes)) ||
        FAILED(COMP_METHOD(five,22,get_fn)(five,&sprite)) ||
        FAILED(IUnknown_QueryInterface(sprite,&shape_type,(void **)&shape)) ||
        FAILED(COMP_METHOD(shapes,13,child_fn)(shapes,shape)) ||
        FAILED(COMP_METHOD(shapes,7,read_color_fn)(shapes,&child_count)) || child_count!=1 ||
        FAILED(COMP_METHOD(shapes,15,commit_fn)(shapes))) ExitProcess(248);
    IUnknown *rect,*rounded;
    struct xy radius={4,6};
    if (FAILED(COMP_METHOD(five,19,get_fn)(five,&rect)) ||
        FAILED(COMP_METHOD(rect,9,size_fn)(rect,extent)) ||
        FAILED(COMP_METHOD(rect,8,read_size_fn)(rect,&size)) || size.x!=320 || size.y!=500 ||
        FAILED(COMP_METHOD(five,20,get_fn)(five,&rounded)) ||
        FAILED(COMP_METHOD(rounded,7,size_fn)(rounded,radius)) ||
        FAILED(COMP_METHOD(rounded,11,size_fn)(rounded,extent)) ||
        FAILED(COMP_METHOD(rounded,6,read_size_fn)(rounded,&size)) || size.x!=4 || size.y!=6 ||
        FAILED(COMP_METHOD(rounded,10,read_size_fn)(rounded,&size)) || size.x!=320 || size.y!=500)
        ExitProcess(248);
    {
        static const IID six_id={0x7a38b2bd,0xcec8,0x4eeb,{0x83,0xf,0xd8,0xd0,0x7a,0xed,0xeb,0xc3}};
        static const IID geom_id={0xe985217c,0x6a17,0x4207,{0xab,0xd8,0x5f,0xd3,0xdd,0x61,0x2a,0x9d}};
        IUnknown *six,*geometry,*geometric;
        typedef HRESULT (WINAPI *create_clip_fn)(IUnknown *,IUnknown *,IUnknown **);
        if (FAILED(IUnknown_QueryInterface(projection,&six_id,(void **)&six)) ||
            FAILED(IUnknown_QueryInterface(rounded,&geom_id,(void **)&geometry)) ||
            FAILED(COMP_METHOD(six,7,create_clip_fn)(six,geometry,&geometric)) ||
            FAILED(COMP_METHOD(geometric,6,get_fn)(geometric,&actual)) || actual!=geometry ||
            FAILED(COMP_METHOD(geometric,7,child_fn)(geometric,NULL))) ExitProcess(248);
        IUnknown_Release(actual);
        IUnknown_Release(geometric);
        IUnknown_Release(geometry);
        IUnknown_Release(six);
    }
    IUnknown_Release(rounded);
    IUnknown_Release(rect);
    IUnknown_Release(shape);
    IUnknown_Release(sprite);
    IUnknown_Release(shapes);
    {
        static const IID with_surface={0xcfa1658b,0x0123,0x4551,{0x88,0x91,0x89,0xbd,0xcc,0x40,0x32,0x2b}};
        IUnknown *maker,*surface;
        if (FAILED(IUnknown_QueryInterface(projection,&with_surface,(void **)&maker)) ||
            FAILED(COMP_METHOD(maker,6,get_fn)(maker,&surface)) ||
            FAILED(COMP_METHOD(surface,7,child_fn)(surface,winrt)) ||
            FAILED(COMP_METHOD(surface,11,size_fn)(surface,extent)) ||
            FAILED(COMP_METHOD(surface,10,read_size_fn)(surface,&size)) || size.x!=320 || size.y!=500 ||
            FAILED(COMP_METHOD(surface,6,get_fn)(surface,&actual)) || actual!=winrt ||
            FAILED(COMP_METHOD(surface,7,child_fn)(surface,NULL))) ExitProcess(248);
        IUnknown_Release(actual);
        IUnknown_Release(surface);
        IUnknown_Release(maker);
    }
    IUnknown_Release(shape_visual);
    IUnknown_Release(five);
    static const IID native_visual={0xfe93b735,0xe574,0x4a5d,{0xa2,0x1a,0xf7,0x05,0xc2,0x19,0x45,0xfa}};
    static const IID visual_partner={0x3b3e3dcf,0xf20f,0x4a83,{0x9b,0xf2,0x76,0x84,0xcd,0xe0,0x78,0x61}};
    IUnknown *parent_native,*same_children,*input;
    BOOLEAN transparent;
    if (FAILED(IUnknown_QueryInterface(parent,&native_visual,(void **)&parent_native)) ||
        FAILED(COMP_METHOD(parent_native,45,get_fn)(parent_native,&same_children)) || same_children!=children ||
        FAILED(IUnknown_QueryInterface(parent,&visual_partner,(void **)&input)) ||
        FAILED(COMP_METHOD(input,11,HRESULT (WINAPI *)(IUnknown *,BOOLEAN))(input,TRUE)) ||
        FAILED(COMP_METHOD(input,10,bool_fn)(input,&transparent)) || !transparent) ExitProcess(253);
    IUnknown_Release(input);
    IUnknown_Release(same_children);
    IUnknown_Release(parent_native);
    IUnknown_Release(children);
    IUnknown_Release(parent);
    static const IID clip_id={0x1ccd2a52,0xcfc7,0x4ace,{0x99,0x83,0x14,0x6b,0xb8,0xeb,0x6a,0x3c}};
    typedef HRESULT (WINAPI *insets_fn)(IUnknown *,FLOAT,FLOAT,FLOAT,FLOAT,IUnknown **);
    IUnknown *inset,*clip;
    if (FAILED(COMP_METHOD(projection,16,insets_fn)(projection,1,2,3,4,&inset)) ||
        FAILED(IUnknown_QueryInterface(inset,&clip_id,(void **)&clip)) ||
        FAILED(COMP_METHOD(winrt,15,child_fn)(winrt,clip)) ||
        FAILED(COMP_METHOD(inset,6,read_scalar_fn)(inset,&opacity)) || opacity!=4 ||
        FAILED(COMP_METHOD(winrt,14,get_fn)(winrt,&actual)) || actual!=clip) ExitProcess(247);
    IUnknown_Release(actual);
    IUnknown *clip_object,*custom;
    if (FAILED(IUnknown_QueryInterface(clip,&object_id,(void **)&clip_object)) ||
        FAILED(COMP_METHOD(clip_object,8,get_fn)(clip_object,&custom)) ||
        FAILED(COMP_METHOD(clip_object,8,get_fn)(clip_object,&actual)) || actual!=custom) ExitProcess(247);
    IUnknown_Release(actual);
    IUnknown_Release(custom);
    IUnknown_Release(clip_object);
    IUnknown_Release(clip);
    IUnknown_Release(inset);

    IUnknown_Release(device);
    if (FAILED(IUnknown_QueryInterface(projection,&unknown,(void **)&other)) || other!=identity) ExitProcess(225);
    IUnknown_Release(other);
    IUnknown_Release(identity);
    if (FAILED(COMP_METHOD(projection,17,get_fn)(projection,&curve)) ||
        FAILED(IUnknown_QueryInterface(projection,&partner_id,(void **)&device))) ExitProcess(226);
    static const IID keyframes={0x126e7f22,0x3ae9,0x4540,{0x9a,0x8a,0xde,0xae,0x8a,0x4a,0x4a,0x84}};
    typedef HRESULT (WINAPI *key_fn)(IUnknown *,FLOAT,FLOAT,IUnknown *);
    typedef HRESULT (WINAPI *duration_fn)(IUnknown *,INT64);
    typedef HRESULT (WINAPI *time_fn)(IUnknown *,INT64 *);
    IUnknown *animation,*frames;
    INT64 duration;
    UINT32 count;
    if (FAILED(COMP_METHOD(projection,20,get_fn)(projection,&animation)) ||
        FAILED(IUnknown_QueryInterface(animation,&keyframes,(void **)&frames)) ||
        FAILED(COMP_METHOD(animation,7,key_fn)(animation,0.5f,3,curve)) ||
        FAILED(COMP_METHOD(animation,7,key_fn)(animation,0.5f,5,NULL)) ||
        FAILED(COMP_METHOD(animation,7,key_fn)(animation,0,1,NULL)) ||
        COMP_METHOD(animation,7,key_fn)(animation,-1,1,NULL)!=E_INVALIDARG ||
        FAILED(COMP_METHOD(frames,14,read_color_fn)(frames,&count)) || count!=2 ||
        FAILED(COMP_METHOD(frames,9,duration_fn)(frames,2000000)) ||
        FAILED(COMP_METHOD(frames,8,time_fn)(frames,&duration)) || duration!=2000000) ExitProcess(243);
    static const IID implicit_map={0x4ba9aa1d,0x57ac,0x54de,{0xa8,0x07,0xb5,0x2e,0x68,0x9b,0xfc,0x04}};
    static const IID animation_base={0x1c2c2999,0xe818,0x48d3,{0xa6,0xdd,0xd7,0x8c,0x82,0xf8,0xac,0xe9}};
    typedef HRESULT (WINAPI *map_fn)(IUnknown *,HSTRING,IUnknown *,BOOLEAN *);
    IUnknown *second,*collection,*map,*anim_base,*match;
    BOOLEAN replaced;
    if (FAILED(WindowsCreateString(L"Opacity",7,&key)) ||
        FAILED(IUnknown_QueryInterface(projection,&compositor2,(void **)&second)) ||
        FAILED(COMP_METHOD(second,11,get_fn)(second,&collection)) ||
        FAILED(IUnknown_QueryInterface(collection,&implicit_map,(void **)&map)) ||
        FAILED(IUnknown_QueryInterface(animation,&animation_base,(void **)&anim_base)) ||
        FAILED(COMP_METHOD(map,10,map_fn)(map,key,anim_base,&replaced)) || replaced ||
        FAILED(COMP_METHOD(map,10,map_fn)(map,key,anim_base,&replaced)) || !replaced ||
        FAILED(COMP_METHOD(map,6,param_fn)(map,key,&match)) || match!=anim_base) ExitProcess(244);
    static const IID animation_type={0x464c4c2c,0x1caa,0x4061,{0x9b,0x40,0xe1,0x3f,0xde,0x15,3,0xca}};
    typedef HRESULT (WINAPI *reference_fn)(IUnknown *,HSTRING,IUnknown *);
    typedef HRESULT (WINAPI *flag_fn)(IUnknown *,BOOLEAN);
    IUnknown *parameters_iface,*step;
    BOOLEAN single;
    if (FAILED(IUnknown_QueryInterface(animation,&animation_type,(void **)&parameters_iface)) ||
        FAILED(COMP_METHOD(parameters_iface,12,reference_fn)(parameters_iface,key,projection)) ||
        FAILED(COMP_METHOD(parameters_iface,13,insert_fn)(parameters_iface,key,1.0f)) ||
        FAILED(COMP_METHOD(parameters_iface,6,commit_fn)(parameters_iface)) ||
        FAILED(COMP_METHOD(second,17,get_fn)(second,&step)) ||
        FAILED(COMP_METHOD(step,13,flag_fn)(step,TRUE)) ||
        FAILED(COMP_METHOD(step,12,bool_fn)(step,&single)) || !single) ExitProcess(249);
    static const IID object4={0x0bb3784c,0x346b,0x4a7c,{0x96,0x6b,0x73,0x10,0x96,0x65,0x53,0xd5}};
    IUnknown *state,*lookup,*controller;
    if (FAILED(COMP_METHOD(projection,18,get_fn)(projection,&properties)) ||
        FAILED(IUnknown_QueryInterface(properties,&object_id,(void **)&state)) ||
        FAILED(IUnknown_QueryInterface(state,&object4,(void **)&lookup)) ||
        FAILED(COMP_METHOD(state,9,reference_fn)(state,key,parameters_iface)) ||
        FAILED(COMP_METHOD(lookup,6,param_fn)(lookup,key,&controller)) || !controller ||
        FAILED(COMP_METHOD(controller,12,commit_fn)(controller)) ||
        FAILED(COMP_METHOD(controller,9,scalar_fn)(controller,0.25f)) ||
        FAILED(COMP_METHOD(controller,8,read_scalar_fn)(controller,&scalar)) || scalar!=0.25f ||
        FAILED(COMP_METHOD(controller,13,commit_fn)(controller))) ExitProcess(250);
    {
        static const IID expr_id={0x6acc5431,0x7d3d,0x4bf3,{0xab,0xb6,0xf4,0x4b,0xdc,0x48,0x88,0xc1}};
        static const void *const methods[]={NULL,batch_add,batch_release,batch_invoke};
        struct batch_receiver receiver={methods,1,0};
        typedef HRESULT (WINAPI *listen_fn)(IUnknown *,struct batch_receiver *,INT64 *);
        IUnknown *expr,*checked,*batch;
        INT64 token;
        if (FAILED(COMP_METHOD(projection,13,get_fn)(projection,&expr)) ||
            FAILED(IUnknown_QueryInterface(expr,&expr_id,(void **)&checked)) ||
            FAILED(COMP_METHOD(projection,21,create_color_fn)(projection,1,&batch)) ||
            FAILED(COMP_METHOD(batch,8,commit_fn)(batch)) ||
            FAILED(COMP_METHOD(batch,11,listen_fn)(batch,&receiver,&token)) || !token ||
            FAILED(COMP_METHOD(device,3,commit_fn)(device)) ||
            FAILED(COMP_METHOD(device,3,commit_fn)(device)) ||
            receiver.calls!=1 || receiver.refs!=1) ExitProcess(191);
        IUnknown_Release(batch);
        IUnknown_Release(checked);
        IUnknown_Release(expr);
    }
    IUnknown_Release(controller);
    IUnknown_Release(lookup);
    IUnknown_Release(state);
    IUnknown_Release(properties);
    IUnknown_Release(step);
    static const IID metadata_id={0xef874ea1,0x5cff,0x4b68,{0x9e,0x30,0xa1,0x51,0x9d,8,0xba,3}};
    typedef HRESULT (WINAPI *set_name_fn)(IUnknown *,HSTRING);
    {
        static const IID partner_anim={0x83112a11,0x8e47,0x4b0c,{0xa5,0x61,0x9e,0x33,0x4d,0x8f,0x88,0xe3}};
        typedef HRESULT (WINAPI *connect_fn)(IUnknown *,const WCHAR *,IUnknown *,IUnknown **);
        typedef HRESULT (WINAPI *enable_fn)(IUnknown *,BOOL);
        IUnknown *props,*partner,*linked,*check;
        if (FAILED(IUnknown_QueryInterface(winrt,&metadata_id,(void **)&props)) ||
            FAILED(IUnknown_QueryInterface(winrt,&partner_anim,(void **)&partner)) ||
            FAILED(IUnknown_QueryInterface(winrt,&object4,(void **)&check)) ||
            FAILED(COMP_METHOD(props,9,child_fn)(props,collection)) ||
            FAILED(COMP_METHOD(partner,5,enable_fn)(partner,FALSE)) ||
            FAILED(COMP_METHOD(winrt,23,scalar_fn)(winrt,0.8f)) ||
            FAILED(COMP_METHOD(check,6,param_fn)(check,key,&controller)) || controller ||
            FAILED(COMP_METHOD(partner,5,enable_fn)(partner,TRUE)) ||
            FAILED(COMP_METHOD(winrt,23,scalar_fn)(winrt,1)) ||
            FAILED(COMP_METHOD(check,6,param_fn)(check,key,&controller)) || !controller ||
            FAILED(COMP_METHOD(partner,3,connect_fn)(partner,L"Opacity",parameters_iface,&linked)) ||
            FAILED(COMP_METHOD(linked,14,commit_fn)(linked)) ||
            FAILED(COMP_METHOD(linked,15,commit_fn)(linked))) ExitProcess(188);
        IUnknown_Release(controller);
        IUnknown_Release(linked);
        IUnknown_Release(check);
        IUnknown_Release(partner);
        IUnknown_Release(props);
        {
            static const IID sprite2={0x588c9664,0x997a,0x4850,{0x91,0xfe,0x53,0xcb,0x58,0xf8,0x1c,0xe9}};
            static const IID shadow_id={0x329e52e2,0x4335,0x49cc,{0xb1,0x4a,0x37,0x78,0x2d,0x10,0xf0,0xc4}};
            IUnknown *drop,*shadow,*owner;
            if (FAILED(COMP_METHOD(second,10,get_fn)(second,&drop)) ||
                FAILED(COMP_METHOD(drop,7,scalar_fn)(drop,16)) ||
                FAILED(COMP_METHOD(drop,6,read_scalar_fn)(drop,&opacity)) || opacity!=16 ||
                FAILED(IUnknown_QueryInterface(drop,&shadow_id,(void **)&shadow)) ||
                FAILED(IUnknown_QueryInterface(winrt,&sprite2,(void **)&owner)) ||
                FAILED(COMP_METHOD(owner,7,child_fn)(owner,shadow)) ||
                FAILED(COMP_METHOD(owner,6,get_fn)(owner,&actual)) || actual!=shadow ||
                FAILED(COMP_METHOD(owner,7,child_fn)(owner,NULL))) ExitProcess(248);
            IUnknown_Release(actual);
            IUnknown_Release(owner);
            static const IID layer2={0x98f9aeeb,0x6f23,0x49f1,{0x90,0xb1,0x1f,0x59,0xa1,0x4f,0xbc,0xe3}};
            IUnknown *layer;
            if (IUnknown_QueryInterface(winrt,&layer2,(void **)&owner)!=E_NOINTERFACE ||
                FAILED(COMP_METHOD(second,12,get_fn)(second,&layer)) ||
                FAILED(IUnknown_QueryInterface(layer,&layer2,(void **)&owner)) ||
                FAILED(COMP_METHOD(owner,7,child_fn)(owner,shadow)) ||
                FAILED(COMP_METHOD(owner,6,get_fn)(owner,&actual)) || actual!=shadow) ExitProcess(248);
            IUnknown_Release(actual);
            IUnknown_Release(owner);
            IUnknown_Release(layer);
            IUnknown_Release(shadow);
            IUnknown_Release(drop);
        }
        IUnknown_Release(winrt);
    }
    IUnknown *metadata;
    if (FAILED(IUnknown_QueryInterface(frames,&metadata_id,(void **)&metadata)) ||
        FAILED(COMP_METHOD(metadata,7,set_name_fn)(metadata,key)) ||
        FAILED(COMP_METHOD(metadata,6,name_fn)(metadata,&copy)) ||
        FAILED(WindowsCompareStringOrdinal(key,copy,&order)) || order) ExitProcess(251);
    WindowsDeleteString(copy);
    IUnknown_Release(metadata);
    static const IID repeat_id={0xddaabd43,0x226d,0x40dc,{0xaa,0x1b,0xe7,0x54,0x92,0x2c,0x37,0xd4}};
    if (FAILED(IUnknown_QueryInterface(frames,&repeat_id,(void **)&metadata)) ||
        FAILED(COMP_METHOD(metadata,5,scalar_fn)(metadata,2.5f)) ||
        FAILED(COMP_METHOD(frames,12,read_color_fn)(frames,&count)) || count!=2) ExitProcess(252);
    IUnknown_Release(metadata);
    IUnknown_Release(parameters_iface);
    IUnknown_Release(match);
    IUnknown_Release(anim_base);
    IUnknown_Release(map);
    IUnknown_Release(collection);
    IUnknown_Release(second);
    WindowsDeleteString(key);
    IUnknown_Release(animation);
    IUnknown_Release(frames);
    struct frame_times {
        LARGE_INTEGER last;
        DXGI_RATIONAL rate;
        LARGE_INTEGER current,frequency,next;
    } frame;
    typedef HRESULT (WINAPI *statistics_fn)(IUnknown *,struct frame_times *);
    if (FAILED(COMP_METHOD(device,4,commit_fn)(device)) ||
        FAILED(COMP_METHOD(device,5,statistics_fn)(device,&frame)) ||
        frame.rate.Numerator!=60 || frame.rate.Denominator!=1 ||
        frame.last.QuadPart>frame.current.QuadPart || frame.next.QuadPart<=frame.current.QuadPart ||
        frame.next.QuadPart-frame.last.QuadPart>(frame.frequency.QuadPart+59)/60) ExitProcess(235);
    typedef UINT (WINAPI *max_texture_fn)(IUnknown *);
    if (FAILED(COMP_METHOD(device,59,commit_fn)(device)) ||
        COMP_METHOD(device,60,max_texture_fn)(device) != 2048 ||
        FAILED(COMP_METHOD(device,36,commit_fn)(device)) ||
        FAILED(COMP_METHOD(device,3,commit_fn)(device))) ExitProcess(227);
    static const IID interop={0xe7894c70,0xaf56,0x4f52,{0xb3,0x82,0x4b,0x3c,0xd2,0x63,0xdc,0x6f}};
    IUnknown *partner,*closed=NULL;
    if (FAILED(IUnknown_QueryInterface(device,&interop,(void **)&partner)) ||
        !partner) ExitProcess(228);
    {
        static const IID publisher={0xfc882465,0xa93e,0x489d,{0x8d,0xec,0xe3,0xd9,0x53,0xeb,0x8a,0x69}};
        static const IID consumer={0xa06cd146,0x3f2c,0x4975,{0xbd,0x5c,0x7d,0xb1,0xec,0x71,0xf2,0xdd}};
        typedef HRESULT (WINAPI *publish_fn)(IUnknown *,REFIID,IUnknown **);
        typedef HRESULT (WINAPI *share_fn)(IUnknown *,IUnknown *,HANDLE *);
        typedef HRESULT (WINAPI *open_fn)(IUnknown *,HANDLE,REFIID,IUnknown **);
        typedef HRESULT (WINAPI *project_fn)(IUnknown *,IUnknown *,REFIID,IUnknown **);
        typedef HRESULT (WINAPI *move_fn)(IUnknown *,float,float,float);
        typedef HRESULT (WINAPI *vec_fn)(IUnknown *,HSTRING,struct xyz *,INT32 *);
        IUnknown *writer,*reader,*projected,*values;
        HANDLE handle;
        struct xyz movement;
        if (FAILED(COMP_METHOD(device,27,publish_fn)(device,&publisher,&writer)) ||
            FAILED(COMP_METHOD(device,28,share_fn)(device,writer,&handle)) ||
            FAILED(COMP_METHOD(device,29,open_fn)(device,handle,&consumer,&reader)) ||
            !CloseHandle(handle) ||
            FAILED(COMP_METHOD(partner,5,project_fn)(partner,reader,&object_id,&projected)) ||
            FAILED(COMP_METHOD(projected,8,get_fn)(projected,&values)) ||
            FAILED(COMP_METHOD(writer,3,move_fn)(writer,7,13,0)) ||
            FAILED(WindowsCreateString(L"Translation",11,&key)) ||
            FAILED(COMP_METHOD(values,20,vec_fn)(values,key,&movement,&status)) ||
            status || movement.x!=7 || movement.y!=13) ExitProcess(189);
        WindowsDeleteString(key);
        typedef HRESULT (WINAPI *matrix_fn)(IUnknown *,HSTRING,FLOAT *,INT32 *);
        FLOAT matrix[16];
        if (FAILED(COMP_METHOD(writer,6,move_fn)(writer,7,13,0)) ||
            FAILED(WindowsCreateString(L"Matrix",6,&key)) ||
            FAILED(COMP_METHOD(values,16,matrix_fn)(values,key,matrix,&status)) ||
            status || matrix[0]!=1 || matrix[5]!=1 || matrix[12]!=7 || matrix[13]!=13) ExitProcess(189);
        WindowsDeleteString(key);
        IUnknown_Release(values);
        IUnknown_Release(projected);
        IUnknown_Release(reader);
        IUnknown_Release(writer);
    }
    if (FAILED(COMP_METHOD(partner,6,commit_fn)(partner)) ||
        COMP_METHOD(projection,17,get_fn)(projection,&closed)!=(HRESULT)0x80000013 || closed) ExitProcess(228);
    IUnknown_Release(partner);
    IUnknown_Release(projection);
    IUnknown_Release(device);
    IUnknown_Release(curve);
    RoUninitialize();
#undef COMP_METHOD
}


/* Exercise the collection factory used by Windows.Globalization. */
static void check_vectors(void)
{
    static const IID factory_id={0x08c77958,0x89bf,0x5cf8,{0xa9,0xcd,0xc7,0x21,0x47,0xb9,0xb3,0xa9}};
    const WCHAR class_name[]=L"Windows.Foundation.Collections.Detail.Vector";
    HMODULE dll=LoadLibraryW(L"wintypes.dll");
    HRESULT (WINAPI *get_factory)(HSTRING,IUnknown **)=(void *)GetProcAddress(dll,"DllGetActivationFactory");
    IUnknown *activation,*factory,*vector,*view;
    HSTRING name,a,b,copy;
    if (!dll || !get_factory || FAILED(WindowsCreateString(class_name,ARRAYSIZE(class_name)-1,&name)) ||
        FAILED(get_factory(name,&activation)) ||
        FAILED(IUnknown_QueryInterface(activation,&factory_id,(void **)&factory))) ExitProcess(210);
    WindowsDeleteString(name);
    IUnknown_Release(activation);
    typedef HRESULT (WINAPI *create_fn)(IUnknown *,IUnknown **);
    typedef HRESULT (WINAPI *append_fn)(IUnknown *,HSTRING);
    typedef HRESULT (WINAPI *find_fn)(IUnknown *,HSTRING,UINT32 *,BOOLEAN *);
    typedef HRESULT (WINAPI *read_fn)(IUnknown *,UINT32,HSTRING *);
    typedef HRESULT (WINAPI *clear_fn)(IUnknown *);
#define METHOD(obj,slot,type) ((type)((const void *const *)(obj)->lpVtbl)[slot])
    if (FAILED(METHOD(factory,27,create_fn)(factory,&vector))) ExitProcess(211);
    // Keep only the vector view alive. The vector owns its elements, and
    // the view owns its own copy of the caller's collection interface IDs.
    IUnknown *objects,*snapshot,*item,*queried;
    struct descriptor { HSTRING names[3]; IID element, vector, view, iterable, iterator; } type={
        {NULL,NULL,NULL}, {0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}},
        {1},{2},{3},{4}
    };
    typedef HRESULT (WINAPI *create_objects_fn)(IUnknown *,const struct descriptor *,IUnknown **);
    if (FAILED(METHOD(factory,30,create_objects_fn)(factory,&type,&objects))) ExitProcess(215);
    const IID view_id=type.view;
    type.view.Data1=9;
    typedef HRESULT (WINAPI *push_fn)(IUnknown *,IUnknown *);
    typedef HRESULT (WINAPI *at_fn)(IUnknown *,UINT32,IUnknown **);
    if (FAILED(METHOD(objects,13,push_fn)(objects,vector)) ||
        FAILED(METHOD(objects,8,create_fn)(objects,&snapshot)) ||
        FAILED(METHOD(objects,15,clear_fn)(objects))) ExitProcess(216);
    IUnknown_Release(objects);
    if (FAILED(IUnknown_QueryInterface(snapshot,&view_id,(void **)&queried))) ExitProcess(218);
    IUnknown_Release(queried);
    if (FAILED(METHOD(snapshot,6,at_fn)(snapshot,0,&item)) || item!=vector) ExitProcess(217);
    IUnknown_Release(item);
    IUnknown_Release(snapshot);
    IUnknown_Release(factory);
    if (FAILED(WindowsCreateString(L"ko-KR",5,&a)) || FAILED(WindowsCreateString(L"ko-KR",5,&b)) ||
        FAILED(METHOD(vector,13,append_fn)(vector,a))) ExitProcess(212);
    WindowsDeleteString(a);
    UINT32 index;
    BOOLEAN found;
    if (FAILED(METHOD(vector,9,find_fn)(vector,b,&index,&found)) || !found || index ||
        FAILED(METHOD(vector,8,create_fn)(vector,&view)) ||
        FAILED(METHOD(vector,15,clear_fn)(vector))) ExitProcess(213);
    IUnknown_Release(vector);
    INT32 order;
    if (FAILED(METHOD(view,6,read_fn)(view,0,&copy)) ||
        FAILED(WindowsCompareStringOrdinal(copy,b,&order)) || order) ExitProcess(214);
    WindowsDeleteString(copy);
    WindowsDeleteString(b);
    IUnknown_Release(view);
    FreeLibrary(dll);
#undef METHOD
}

static void check_directwrite(IDWriteFactory *factory, IDWriteTextFormat *format)
{
    static const IID factory6_iid={0xf3744d80,0x21f7,0x42eb,{0xb3,0x5d,0x99,0x5b,0xc7,0x2f,0xc2,0x23}};
    static const IID layout4_iid={0x05a9bf42,0x223f,0x4441,{0xb5,0xfb,0x82,0x63,0x68,0x5f,0x55,0xe9}};
    IDWriteFactory6 *factory6;
    IDWriteFontSet1 *set;
    IDWriteFontCollection2 *collection;
    IDWriteFontList2 *matches;
    IDWriteFontFaceReference1 *reference;
    IDWriteFontFace5 *face;
    IDWriteTextLayout *base;
    IDWriteTextLayout4 *layout;
    DWRITE_FONT_AXIS_VALUE weight={DWRITE_FONT_AXIS_TAG_WEIGHT,700}, value;
    DWRITE_TEXT_RANGE span={1,2}, returned;
    UINT32 index;
    BOOL found;

    if (FAILED(IDWriteFactory_QueryInterface(factory,&factory6_iid,(void **)&factory6)) ||
        FAILED(IDWriteFactory6_GetSystemFontSet(factory6,FALSE,&set)) ||
        !IDWriteFontSet1_GetFontCount(set)) ExitProcess(201);
    if (FAILED(IDWriteFontSet1_GetFontFaceReference(set,0,&reference)) ||
        FAILED(IDWriteFontSet1_FindFontFaceReference(set,(IDWriteFontFaceReference *)reference,&index,&found)) ||
        !found || index) ExitProcess(202);
    IDWriteFontFaceReference1_Release(reference);
    if (FAILED(IDWriteFontSet1_CreateFontFace(set,0,&face)) ||
        FAILED(IDWriteFontSet1_FindFontFace(set,(IDWriteFontFace *)face,&index,&found)) ||
        !found || index) ExitProcess(203);
    UINT32 count=IDWriteFontFace5_GetFontAxisValueCount(face);
    DWRITE_FONT_AXIS_VALUE axes[32];
    if (count < 4 || count > 32 || SUCCEEDED(IDWriteFontFace5_GetFontAxisValues(face,NULL,0)) ||
        FAILED(IDWriteFontFace5_GetFontAxisValues(face,axes,count))) ExitProcess(204);
    IDWriteFontFace5_Release(face);
    IDWriteFontSet1_Release(set);
    if (FAILED(IDWriteFactory6_GetSystemFontCollection(factory6,FALSE,DWRITE_FONT_FAMILY_MODEL_WEIGHT_STRETCH_STYLE,&collection)) ||
        FAILED(IDWriteFontCollection2_GetMatchingFonts(collection,L"Arial",&weight,1,&matches)) ||
        !IDWriteFontList2_GetFontCount(matches)) ExitProcess(205);
    IDWriteFontList2_Release(matches);
    IDWriteFontCollection2_Release(collection);
    /* Both family models share the system set, including TTC files with
     * multiple faces. Exercise the second pass after dropping the first. */
    if (FAILED(IDWriteFactory6_GetSystemFontCollection(factory6,FALSE,DWRITE_FONT_FAMILY_MODEL_TYPOGRAPHIC,&collection)) ||
        IDWriteFontCollection2_GetFontFamilyModel(collection)!=DWRITE_FONT_FAMILY_MODEL_TYPOGRAPHIC ||
        FAILED(IDWriteFontCollection2_GetMatchingFonts(collection,L"Arial",&weight,1,&matches)) ||
        !IDWriteFontList2_GetFontCount(matches)) ExitProcess(255);
    IDWriteFontList2_Release(matches);
    IDWriteFontCollection2_Release(collection);
    IDWriteFactory6_Release(factory6);

    if (FAILED(IDWriteFactory_CreateTextLayout(factory,L"abcd",4,format,240,64,&base)) ||
        FAILED(IDWriteTextLayout_QueryInterface(base,&layout4_iid,(void **)&layout))) ExitProcess(206);
    if (FAILED(IDWriteTextLayout4_SetFontAxisValues(layout,&weight,1,span))) ExitProcess(207);
    weight.value=300;
    if (IDWriteTextLayout4_GetFontAxisValueCount(layout,0) ||
        IDWriteTextLayout4_GetFontAxisValueCount(layout,3) ||
        IDWriteTextLayout4_GetFontAxisValueCount(layout,1)!=1 ||
        FAILED(IDWriteTextLayout4_GetFontAxisValues(layout,2,&value,1,&returned)) ||
        value.axisTag!=weight.axisTag || value.value!=700 ||
        returned.startPosition!=1 || returned.length!=2) ExitProcess(208);
    if (FAILED(IDWriteTextLayout4_SetFontAxisValues(layout,NULL,0,span)) ||
        IDWriteTextLayout4_GetFontAxisValueCount(layout,1)) ExitProcess(209);
    IDWriteTextLayout4_Release(layout);
    IDWriteTextLayout_Release(base);
}

struct test_renderer {
    const struct renderer_vtable {
        IUnknownVtbl base;
        HRESULT (WINAPI *render)(struct test_renderer *);
    } *lpVtbl;
    UINT draws;
};
static HRESULT WINAPI render_frame(struct test_renderer *renderer)
{
    ++renderer->draws;
    return S_OK;
}

static void check_shared_texture(ID3D11Device *device,ID3D11Device *reader,DXGI_FORMAT format)
{
    static const GUID resource_id={0x30961379,0x4609,0x4a41,{0x99,0x8e,0x54,0xfe,0x56,0x7e,0xe0,0xc1}};
    D3D11_TEXTURE2D_DESC desc={32,32,1,1,format,{1,0},D3D11_USAGE_DEFAULT,
        D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET,0,
        D3D11_RESOURCE_MISC_SHARED|D3D11_RESOURCE_MISC_SHARED_NTHANDLE};
    ID3D11Texture2D *texture=NULL;
    IDXGIResource1 *resource=NULL;
    HANDLE handle=NULL,again=NULL;
    DWORD access=DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE;
    if (FAILED(ID3D11Device_CreateTexture2D(device,&desc,NULL,&texture)) ||
        FAILED(ID3D11Texture2D_QueryInterface(texture,&resource_id,(void **)&resource))) ExitProcess(123);
    ID3D11Texture2D_GetDesc(texture,&desc);
    ID3D11Texture2D_Release(texture);
    if (desc.Format!=format || FAILED(IDXGIResource1_CreateSharedHandle(resource,NULL,access,NULL,&handle)) ||
        !handle || IDXGIResource1_CreateSharedHandle(resource,NULL,access,NULL,&again)!=DXGI_ERROR_INVALID_CALL ||
        again) ExitProcess(124);
    static const IID texture_id={0x6f15aaf2,0xd208,0x4e89,{0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
    ID3D11Texture2D *opened=NULL;
    if (FAILED(ID3D11Device_OpenSharedResource(reader,handle,&texture_id,(void **)&opened)) ||
        !opened || !CloseHandle(handle)) ExitProcess(141);
    IDXGIResource1_Release(resource);
    ID3D11Device *owner=NULL;
    ID3D11Texture2D_GetDevice(opened,&owner);
    ID3D11Texture2D_GetDesc(opened,&desc);
    if (owner!=reader || desc.Format!=format || desc.Width!=32 || desc.Height!=32) ExitProcess(142);
    ID3D11Device_Release(owner);
    ID3D11Texture2D_Release(opened);

    if (format!=DXGI_FORMAT_B8G8R8A8_UNORM) return;
    desc.MiscFlags=0;
    IDXGISurface2 *view=NULL;
    UINT index=99;
    if (FAILED(ID3D11Device_CreateTexture2D(device,&desc,NULL,&texture)) ||
        FAILED(ID3D11Texture2D_QueryInterface(texture,&resource_id,(void **)&resource)) ||
        IDXGIResource1_CreateSharedHandle(resource,NULL,access,NULL,&again)!=DXGI_ERROR_INVALID_CALL ||
        IDXGIResource1_CreateSubresourceSurface(resource,1,&view)!=E_INVALIDARG || view ||
        FAILED(IDXGIResource1_CreateSubresourceSurface(resource,0,&view))) ExitProcess(143);
    IDXGIResource1_Release(resource);
    ID3D11Texture2D_Release(texture);
    if (FAILED(IDXGISurface2_GetResource(view,&texture_id,(void **)&opened,&index)) ||
        opened!=texture || index) ExitProcess(144);
    ID3D11Texture2D_Release(opened);
    IDXGISurface2_Release(view);
}

static void check_matrices(HMODULE module)
{
    typedef D2D1_MATRIX_3X2_F Matrix;
    void (WINAPI *rotate)(FLOAT,D2D1_POINT_2F,Matrix *)=(void *)GetProcAddress(module,MAKEINTRESOURCEA(2));
    void (WINAPI *skew)(FLOAT,FLOAT,D2D1_POINT_2F,Matrix *)=(void *)GetProcAddress(module,MAKEINTRESOURCEA(3));
    BOOL (WINAPI *invertible)(const Matrix *)=(void *)GetProcAddress(module,MAKEINTRESOURCEA(4));
    BOOL (WINAPI *invert)(Matrix *)=(void *)GetProcAddress(module,MAKEINTRESOURCEA(5));
    Matrix m={0};
    D2D1_POINT_2F center={2,3};
    if (!rotate || !skew || !invertible || !invert || invertible(&m) || invert(&m) ||
        !GetProcAddress(module,MAKEINTRESOURCEA(8))) ExitProcess(120);
    rotate(90,center,&m);
    if (!(m._12>0.999f && m._31>4.999f && m._31<5.001f &&
          invertible(&m) && invert(&m) && m._12< -0.999f)) ExitProcess(121);
    skew(45,0,center,&m);
    if (!(m._21>0.999f && m._21<1.001f && m._31< -2.999f && m._31> -3.001f)) ExitProcess(122);
}

static void check_shadow_geometry(ID2D1Factory *factory)
{
    D2D1_RECT_F outer={0,0,90,60};
    D2D1_ROUNDED_RECT hole={{4,4,86,56},6,6};
    ID2D1RectangleGeometry *bounds=NULL;
    ID2D1RoundedRectangleGeometry *panel=NULL;
    ID2D1PathGeometry *path=NULL;
    ID2D1GeometrySink *sink=NULL;
    UINT32 figures=0;
    if (FAILED(ID2D1Factory_CreateRectangleGeometry(factory,&outer,&bounds)) ||
        FAILED(ID2D1Factory_CreateRoundedRectangleGeometry(factory,&hole,&panel)) ||
        FAILED(ID2D1Factory_CreatePathGeometry(factory,&path)) ||
        FAILED(ID2D1PathGeometry_Open(path,&sink))) ExitProcess(101);
    ID2D1SimplifiedGeometrySink *output=(ID2D1SimplifiedGeometrySink *)sink;
    if (FAILED(ID2D1Geometry_CombineWithGeometry((ID2D1Geometry *)bounds,
            (ID2D1Geometry *)panel,D2D1_COMBINE_MODE_EXCLUDE,NULL,0.25f,output)) ||
        FAILED(ID2D1SimplifiedGeometrySink_Close(output)) ||
        FAILED(ID2D1PathGeometry_GetFigureCount(path,&figures)) || figures!=2) ExitProcess(102);
    IUnknown_Release((IUnknown *)sink);
    IUnknown_Release((IUnknown *)path);
    IUnknown_Release((IUnknown *)panel);
    IUnknown_Release((IUnknown *)bounds);
}
#endif
#endif

static IDXGIAdapter1 *find_warp_adapter(HMODULE dxgi)
{
    static const IID factory_iid={0x770aae78,0xf26f,0x4dba,{0xa8,0x29,0x25,0x3c,0x83,0xd1,0xb3,0x87}};
    HRESULT (WINAPI *create)(REFIID,void **)=(void *)GetProcAddress(dxgi,"CreateDXGIFactory1");
    IDXGIFactory1 *factory=NULL;
    if (!create) ExitProcess(51);
    HRESULT hr=create(&factory_iid,(void **)&factory);
    if (FAILED(hr)) ExitProcess(hr);

    for (UINT index=0;;index++) {
        IDXGIAdapter1 *adapter=NULL;
        hr=IDXGIFactory1_EnumAdapters1(factory,index,&adapter);
        if (FAILED(hr)) ExitProcess(hr);

        DXGI_ADAPTER_DESC1 desc;
        hr=IDXGIAdapter1_GetDesc1(adapter,&desc);
        if (FAILED(hr)) ExitProcess(hr);
        if (desc.VendorId==0x1414 && desc.DeviceId==0x8c &&
            (desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) {
            IDXGIFactory1_Release(factory);
            return adapter;
        }
        IDXGIAdapter1_Release(adapter);
    }
}

#if defined(PROBE_READBACK) || defined(PROBE_D2D_TEXT)
static ID3D11Texture2D *create_target(ID3D11Device *device,UINT width,UINT height)
{
    D3D11_TEXTURE2D_DESC desc={
        .Width=width, .Height=height, .MipLevels=1, .ArraySize=1,
        .Format=DXGI_FORMAT_B8G8R8A8_UNORM, .SampleDesc={.Count=1},
        .Usage=D3D11_USAGE_DEFAULT, .BindFlags=D3D11_BIND_RENDER_TARGET
#if defined(PROBE_BROWSER) && defined(PROBE_D2D_TEXT)
            |D3D11_BIND_SHADER_RESOURCE
#endif
            ,
    };
    ID3D11Texture2D *target=NULL;
    HRESULT hr=ID3D11Device_CreateTexture2D(device,&desc,NULL,&target);
    if (FAILED(hr)) ExitProcess(hr);
    if (!target) ExitProcess(56);
    return target;
}

static void check_pixels(ID3D11Device *device,ID3D11DeviceContext *context,ID3D11Texture2D *target,
                         const BYTE expected[4])
{
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D_GetDesc(target,&desc);
    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *staging=NULL;
    HRESULT hr=ID3D11Device_CreateTexture2D(device,&desc,NULL,&staging);
    if (FAILED(hr)) ExitProcess(hr);
    if (!staging) ExitProcess(58);

    ID3D11DeviceContext_CopyResource(context,(ID3D11Resource *)staging,(ID3D11Resource *)target);
    D3D11_MAPPED_SUBRESOURCE map;
    hr=ID3D11DeviceContext_Map(context,(ID3D11Resource *)staging,0,D3D11_MAP_READ,0,&map);
    if (FAILED(hr)) ExitProcess(hr);
    if (!map.pData || map.RowPitch<desc.Width*4) ExitProcess(59);
    UINT ink=0,background=0;
#ifdef PROBE_BROWSER
    UINT scaled=0,scaledLeft=48,scaledRight=0,scaledTop=48,scaledBottom=0;
#endif
    for (UINT y=0;y<desc.Height;y++) {
        const BYTE *row=(const BYTE *)map.pData+y*map.RowPitch;
        for (UINT x=0;x<desc.Width;x++) {
            const BYTE *pixel=row+x*4;
            if (expected) {
                for (UINT channel=0;channel<4;channel++)
                    if (pixel[channel]!=expected[channel]) ExitProcess(60);
            } else {
#ifdef PROBE_BROWSER
                if (x>=51 && x<53 && y>=38 && y<40) {
                    if (*(const DWORD *)pixel!=0xff445500u+3*(y-38)+x-51) ExitProcess(145);
                    continue;
                }
                if (x>=48 && x<60 && y>=22 && y<32) {
                    DWORD color=x<54 ? 0xff445566u : 0xff778899u;
                    if (x>=50 && x<52 && y==24) color=0xffbbaa99u;
                    if (x>=54 && x<58 && y>=26 && y<28) color=0xff00ff00u;
                    if (*(const DWORD *)pixel!=color) ExitProcess(92);
                    continue;
                }
#endif
                if (pixel[0]!=pixel[1] || pixel[1]!=pixel[2] || pixel[3]!=255) ExitProcess(71);
#ifdef PROBE_BROWSER
                if (x>=28 && x<48) {
                    if (pixel[0]) {
                        ++scaled;
                        if (x<scaledLeft) scaledLeft=x;
                        if (x>scaledRight) scaledRight=x;
                        if (y<scaledTop) scaledTop=y;
                        if (y>scaledBottom) scaledBottom=y;
                    }
                    continue;
                }
                if (x>=48 && x<60 && y>=17 && y<21) {
                    if (x>49 && x<58 && pixel[0]!=255) ExitProcess(129);
                    continue;
                }
                if (x>=48) {
                    if (pixel[0]!=(x<60 && y>=4 && y<16 ? 255 : 0)) ExitProcess(90);
                    continue;
                }
#endif
                if (pixel[0]) ink++;
                else background++;
            }
        }
    }
#ifdef PROBE_BROWSER
    if (!expected && (!scaled || scaledLeft<29 || scaledRight>=44 || scaledTop<26 ||
        scaledBottom>=46 || scaledRight-scaledLeft<7 || scaledBottom-scaledTop<8)) ExitProcess(224);
#endif
    if (!expected && (!ink || !background)) ExitProcess(72);
    ID3D11DeviceContext_Unmap(context,(ID3D11Resource *)staging,0);
    ID3D11Texture2D_Release(staging);
}
#endif

#ifdef PROBE_READBACK
static void check_readback(ID3D11Device *device,ID3D11DeviceContext *context)
{
    static const FLOAT clear_color[]={1.0f,1.0f,0.0f,1.0f};
    static const BYTE expected[]={0,255,255,255};
    ID3D11Texture2D *target=create_target(device,7,3);
    ID3D11RenderTargetView *view=NULL;
    HRESULT hr=ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource *)target,NULL,&view);
    if (FAILED(hr)) ExitProcess(hr);
    if (!view) ExitProcess(57);

    ID3D11DeviceContext_ClearRenderTargetView(context,view,clear_color);
    check_pixels(device,context,target,expected);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(target);
}
#endif

#ifdef PROBE_D2D_TEXT
#ifdef PROBE_BROWSER
static void check_dc_target(ID2D1Factory *factory)
{
    HDC dc=CreateCompatibleDC(NULL);
    BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),8,-6,1,32,BI_RGB}};
    DWORD *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void **)&bits,NULL,0);
    HGDIOBJ old=SelectObject(dc,bitmap);
    if (!dc || !bitmap || !old || old==HGDI_ERROR) ExitProcess(150);
    for (unsigned i=0;i<48;i++) bits[i]=0xff102030;
    const D2D1_RENDER_TARGET_PROPERTIES props={
        .pixelFormat={DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE},.dpiX=96,.dpiY=96};
    const RECT bounds={2,1,6,5};
    ID2D1DCRenderTarget *target=NULL;
    if (FAILED(ID2D1Factory_CreateDCRenderTarget(factory,&props,&target)) ||
        FAILED(ID2D1DCRenderTarget_BindDC(target,dc,&bounds))) ExitProcess(151);
    ID2D1RenderTarget *rt=(ID2D1RenderTarget *)target;
    D2D1_COLOR_F red={1,0,0,1};
    D2D1_RECT_F clip={1,1,4,3};
    ID2D1RenderTarget_BeginDraw(rt);
    ID2D1RenderTarget_PushAxisAlignedClip(rt,&clip,D2D1_ANTIALIAS_MODE_ALIASED);
    ID2D1RenderTarget_Clear(rt,&red);
    ID2D1RenderTarget_PopAxisAlignedClip(rt);
    if (FAILED(ID2D1RenderTarget_EndDraw(rt,NULL,NULL))) ExitProcess(152);
    for (unsigned y=0;y<6;y++) for (unsigned x=0;x<8;x++)
        if ((bits[y*8+x]&0xffffff)!=(x>=3 && x<6 && y>=2 && y<4 ? 0xff0000 : 0x102030)) ExitProcess(153);
    IUnknown_Release((IUnknown *)target);
    SelectObject(dc,old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

/* Draw and reuse an offscreen texture, then release the render target while
 * the bitmap is still live. check_pixels verifies the composited result. */
static void check_compatible_bitmap(ID2D1DeviceContext *context)
{
    ID2D1RenderTarget *rt=(ID2D1RenderTarget *)context;
    const D2D1_SIZE_F logical={2,1};
    const D2D1_SIZE_U pixels={4,2};
    ID2D1BitmapRenderTarget *target=NULL;
    HRESULT hr=ID2D1RenderTarget_CreateCompatibleRenderTarget(rt,&logical,&pixels,NULL,0,&target);
    if (FAILED(hr)) ExitProcess(hr);
    ID2D1RenderTarget *inner=(ID2D1RenderTarget *)target;
    FLOAT x=0,y=0;
    ID2D1RenderTarget_GetDpi(inner,&x,&y);
    if (x!=192 || y!=192 || ID2D1RenderTarget_GetPixelSize(inner).width!=4 ||
        ID2D1RenderTarget_GetSize(inner).height!=1) ExitProcess(166);
    const D2D1_COLOR_F white={1,1,1,1},green={0,1,0,1};
    ID2D1RenderTarget_BeginDraw(inner);
    ID2D1RenderTarget_Clear(inner,&white);
    if (FAILED(ID2D1RenderTarget_EndDraw(inner,NULL,NULL))) ExitProcess(167);
    ID2D1Bitmap *image=NULL;
    if (FAILED(ID2D1BitmapRenderTarget_GetBitmap(target,&image)) || !image) ExitProcess(168);
    const D2D1_POINT_2F origin={50,24};
    ID2D1DeviceContext_DrawImage(context,(struct ID2D1Image *)image,&origin,NULL,
        D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR,D2D1_COMPOSITE_MODE_MASK_INVERT);
    ID2D1RenderTarget_BeginDraw(inner);
    ID2D1RenderTarget_Clear(inner,&green);
    if (FAILED(ID2D1RenderTarget_EndDraw(inner,NULL,NULL))) ExitProcess(169);
    ID2D1RenderTarget_Release(inner);
    const D2D1_RECT_F dst={54,26,58,28};
    ID2D1RenderTarget_DrawBitmap(rt,image,&dst,1,D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR,NULL);
    ID2D1Bitmap_Release(image);
}
#endif
static void check_d2d_text(ID3D11Device *device,ID3D11DeviceContext *immediate)
{
    static const IID surface_iid={0xcafcb56c,0x6ac3,0x4889,{0xbf,0x47,0x9e,0x23,0xbb,0xd2,0x60,0xec}};
    static const IID write_iid={0xb859ee5a,0xd838,0x4b5b,{0xa2,0xe8,0x1a,0xdc,0x7d,0x93,0xdb,0x48}};
#ifdef PROBE_BROWSER
    HMODULE d2d=LoadLibraryW(L"d2d1.dll");
#else
    HMODULE d2d=load_system_library(L"d2d1.dll");
#endif
    HMODULE write=load_system_library(L"dwrite.dll");
    if (!d2d || !write) ExitProcess(66);
    HRESULT (WINAPI *create_context)(IDXGISurface *,const D2D1_CREATION_PROPERTIES *,ID2D1DeviceContext **)=
        (void *)GetProcAddress(d2d,"D2D1CreateDeviceContext");
    HRESULT (WINAPI *create_write)(DWRITE_FACTORY_TYPE,REFIID,IUnknown **)=
        (void *)GetProcAddress(write,"DWriteCreateFactory");
    if (!create_context || !create_write) ExitProcess(67);

    ID3D11Texture2D *target=create_target(device,64,48);
    IDXGISurface *surface=NULL;
    HRESULT hr=ID3D11Texture2D_QueryInterface(target,&surface_iid,(void **)&surface);
    if (FAILED(hr)) ExitProcess(hr);
    if (!surface) ExitProcess(68);
    ID2D1DeviceContext *context=NULL;
#ifdef PROBE_BROWSER
    static const IID factory_id={0xbb12d362,0xdaee,0x4b9a,{0xaa,0x1d,0x14,0xba,0x40,0x1c,0xfa,0x1f}};
    static const IID dxgi_id={0x54ec77fa,0x1377,0x44e6,{0x8c,0x32,0x88,0xfd,0x5f,0x44,0xc8,0x4c}};
    HRESULT (WINAPI *create_factory)(D2D1_FACTORY_TYPE,REFIID,const D2D1_FACTORY_OPTIONS *,void **)=
        (void *)GetProcAddress(d2d,"D2D1CreateFactory");
    ID2D1Factory1 *f=NULL;
    ID2D1Device *d=NULL;
    ID2D1DeviceContext *brush_context=NULL;
    IDXGIDevice *dx=NULL;
    ID2D1Bitmap1 *bitmap=NULL;
    if (!create_factory || FAILED(create_factory(D2D1_FACTORY_TYPE_MULTI_THREADED,&factory_id,NULL,(void **)&f)) ||
        FAILED(ID3D11Device_QueryInterface(device,&dxgi_id,(void **)&dx)) ||
        FAILED(ID2D1Factory1_CreateDevice(f,dx,&d)) ||
        FAILED(ID2D1Device_CreateDeviceContext(d,D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&context)) ||
        FAILED(ID2D1Device_CreateDeviceContext(d,D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&brush_context)) ||
        FAILED(ID2D1DeviceContext_CreateBitmapFromDxgiSurface(context,surface,NULL,&bitmap))) ExitProcess(96);
    check_dc_target((ID2D1Factory *)f);
    D3D11_BUFFER_DESC vertices={96,D3D11_USAGE_DYNAMIC,D3D11_BIND_VERTEX_BUFFER,D3D11_CPU_ACCESS_WRITE};
    ID3D11Buffer *vb=NULL;
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(ID3D11Device_CreateBuffer(device,&vertices,NULL,&vb))) ExitProcess(126);
    for (UINT n=0;n<2;n++) {
        if (FAILED(ID3D11DeviceContext_Map(immediate,(ID3D11Resource *)vb,0,
                n?D3D11_MAP_WRITE_NO_OVERWRITE:D3D11_MAP_WRITE_DISCARD,0,&mapped)) || !mapped.pData)
            ExitProcess(127);
        ((DWORD *)mapped.pData)[n]=n;
        ID3D11DeviceContext_Unmap(immediate,(ID3D11Resource *)vb,0);
    }
    ID3D11Buffer_Release(vb);
    D3D11_BUFFER_DESC indices={64,D3D11_USAGE_DYNAMIC,D3D11_BIND_INDEX_BUFFER,D3D11_CPU_ACCESS_WRITE};
    D3D11_BUFFER_DESC constants={16,D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
    ID3D11Buffer *ib=NULL,*cb=NULL,*bound=NULL;
    if (FAILED(ID3D11Device_CreateBuffer(device,&indices,NULL,&ib)) ||
        FAILED(ID3D11Device_CreateBuffer(device,&constants,NULL,&cb))) ExitProcess(149);
    UINT values[]={1,2,3,4},offset=0;
    DXGI_FORMAT index_format=DXGI_FORMAT_UNKNOWN;
    ID3D11DeviceContext_UpdateSubresource(immediate,(ID3D11Resource *)cb,0,NULL,values,0,0);
    ID3D11DeviceContext_IASetIndexBuffer(immediate,ib,DXGI_FORMAT_R16_UINT,2);
    ID3D11DeviceContext_VSSetConstantBuffers(immediate,2,1,&cb);
    ID3D11Buffer_Release(ib);
    ID3D11Buffer_Release(cb);
    ID3D11DeviceContext_IAGetIndexBuffer(immediate,&bound,&index_format,&offset);
    if (bound!=ib || index_format!=DXGI_FORMAT_R16_UINT || offset!=2) ExitProcess(150);
    ID3D11Buffer_Release(bound);
    ID3D11DeviceContext_VSGetConstantBuffers(immediate,2,1,&bound);
    if (bound!=cb) ExitProcess(151);
    ID3D11Buffer_Release(bound);
    ID3D11DeviceContext_ClearState(immediate);
    ID3D11DeviceContext_VSGetConstantBuffers(immediate,2,1,&bound);
    if (bound) ExitProcess(152);
    ID3D11DeviceContext_IAGetIndexBuffer(immediate,&bound,&index_format,&offset);
    if (bound || index_format || offset) ExitProcess(153);
    check_matrices(d2d);
    check_shadow_geometry((ID2D1Factory *)f);
    ID2D1RectangleGeometry *marker=NULL;
    const D2D1_RECT_F area={48,4,54,16};
    D2D1_RECT_F measured;
    if (FAILED(ID2D1Factory_CreateRectangleGeometry((ID2D1Factory *)f,&area,&marker)) ||
        FAILED(ID2D1Geometry_GetBounds((ID2D1Geometry *)marker,NULL,&measured)) ||
        measured.left!=48 || measured.top!=4 || measured.right!=54 || measured.bottom!=16) ExitProcess(125);
    check_composition_interop(device,(IUnknown *)d);
    IUnknown_Release((IUnknown *)d);
    IUnknown_Release((IUnknown *)f);
    IDXGIDevice_Release(dx);
#else
    hr=create_context(surface,NULL,&context);
    if (FAILED(hr)) ExitProcess(hr);
#endif
    IDWriteFactory *factory=NULL;
    hr=create_write(DWRITE_FACTORY_TYPE_SHARED,&write_iid,(IUnknown **)&factory);
    if (FAILED(hr)) ExitProcess(hr);
    if (!context || !factory) ExitProcess(68);
    ID2D1RenderTarget *render=(ID2D1RenderTarget *)context;

    IDWriteTextFormat *format=NULL;
    hr=IDWriteFactory_CreateTextFormat(factory,L"Arial",NULL,DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,32.0f,L"en-US",&format);
    if (FAILED(hr)) ExitProcess(hr);
    const D2D1_COLOR_F black={0,0,0,1},white={1,1,1,1};
    const D2D1_RECT_F box={2,2,62,46};
    ID2D1SolidColorBrush *brush=NULL;
#ifdef PROBE_BROWSER
    check_vectors();
    check_directwrite(factory,format);
    /* XAML caches brushes across contexts on the same D2D device. */
    hr=ID2D1RenderTarget_CreateSolidColorBrush((ID2D1RenderTarget *)brush_context,&white,NULL,&brush);
    IUnknown_Release((IUnknown *)brush_context);
#else
    hr=ID2D1RenderTarget_CreateSolidColorBrush(render,&white,NULL,&brush);
#endif
    if (FAILED(hr)) ExitProcess(hr);
    if (!format || !brush) ExitProcess(69);
    ID2D1RenderTarget_SetTextAntialiasMode(render,D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    ID2D1RenderTarget_BeginDraw(render);
#ifdef PROBE_BROWSER
    static const GUID compositor_id={0x2ea67ed7,0xd42e,0x4c07,{0x9d,0xd5,0xa9,0x1e,0xa2,0x3e,0x01,0xd2}};
    IUnknown *private_context=NULL;
    if (FAILED(IUnknown_QueryInterface((IUnknown *)context,&compositor_id,(void **)&private_context))) ExitProcess(146);
    typedef void (WINAPI *set_compositor_target)(IUnknown *,struct ID2D1Image *,IUnknown *);
    ((set_compositor_target)((void **)private_context->lpVtbl)[7])(private_context,(struct ID2D1Image *)bitmap,NULL);
    static const struct renderer_vtable callbacks={.render=render_frame};
    struct test_renderer renderer={&callbacks};
    typedef void (WINAPI *draw_primitives)(IUnknown *,struct test_renderer *);
    ((draw_primitives)((void **)private_context->lpVtbl)[15])(private_context,&renderer);
    if (renderer.draws!=1) ExitProcess(148);
    IUnknown_Release(private_context);
    struct ID2D1Image *current=NULL;
    ID2D1DeviceContext_GetTarget(context,&current);
    if (current!=(struct ID2D1Image *)bitmap) ExitProcess(147);
    IUnknown_Release((IUnknown *)current);
    IUnknown_Release((IUnknown *)bitmap);
    const D2D1_RECT_F full_clip={0,0,64,48};
    ID2D1RenderTarget_PushAxisAlignedClip(render,&full_clip,D2D1_ANTIALIAS_MODE_ALIASED);
    ID2D1RenderTarget_Clear(render,NULL);
    ID2D1RenderTarget_PopAxisAlignedClip(render);
#endif
    ID2D1RenderTarget_Clear(render,&black);
#ifdef PROBE_BROWSER
    D2D1_STROKE_STYLE_PROPERTIES stroke={.miterLimit=10};
    ID2D1StrokeStyle *style=NULL;
    ID2D1RectangleGeometry *strokeBox=NULL;
    const D2D1_RECT_F outline={49,18,59,20};
    if (FAILED(ID2D1Factory_CreateStrokeStyle((ID2D1Factory *)f,&stroke,NULL,0,&style)) ||
        FAILED(ID2D1Factory_CreateRectangleGeometry((ID2D1Factory *)f,&outline,&strokeBox))) ExitProcess(128);
    D2D1_RECT_F enlarged;
    ID2D1Geometry *geometry=(ID2D1Geometry *)strokeBox;
    if (FAILED(geometry->lpVtbl->GetWidenedBounds(geometry,2,style,NULL,.25f,&enlarged)) ||
        enlarged.left!=48 || enlarged.top!=17 || enlarged.right!=60 || enlarged.bottom!=21) ExitProcess(130);
    ID2D1RenderTarget_DrawGeometry(render,(ID2D1Geometry *)strokeBox,(ID2D1Brush *)brush,2,style);
    IUnknown_Release((IUnknown *)strokeBox);
    IUnknown_Release((IUnknown *)style);
    const D2D1_BITMAP_PROPERTIES properties={{DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED},96,96};
    const D2D1_SIZE_U size={2,1};
    const DWORD texels[]={0xff445566,0xff778899};
    ID2D1Bitmap *image=NULL;
    hr=ID2D1RenderTarget_CreateBitmap(render,size,texels,sizeof(texels),&properties,&image);
    if (FAILED(hr)) ExitProcess(hr);
    const D2D1_RECT_F destination={48,22,60,32};
    ID2D1RenderTarget_DrawBitmap(render,image,&destination,1,D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR,NULL);
    ID2D1Bitmap_Release(image);
    check_compatible_bitmap(context);
    const D2D1_RECT_F right={54,4,60,16};
    ID2D1RenderTarget_FillRectangle(render,&right,(ID2D1Brush *)brush);
    ID2D1RenderTarget_FillGeometry(render,(ID2D1Geometry *)marker,(ID2D1Brush *)brush,NULL);
    IUnknown_Release((IUnknown *)marker);
#endif
    ID2D1RenderTarget_DrawText(render,L"A",1,format,&box,(ID2D1Brush *)brush,
                              D2D1_DRAW_TEXT_OPTIONS_NONE,DWRITE_MEASURING_MODE_NATURAL);
#ifdef PROBE_BROWSER
    /* XAML sizes the texture with GetGlyphRunWorldBounds before drawing.
     * Shrinking only the bounds clips the top or right part of the glyph. */
    const D2D1_MATRIX_3X2_F scaled={.5f,0,0,.5f,29,26};
    ID2D1RenderTarget_SetTransform(render,&scaled);
    ID2D1RenderTarget_DrawText(render,L"A",1,format,&box,(ID2D1Brush *)brush,
                              D2D1_DRAW_TEXT_OPTIONS_NONE,DWRITE_MEASURING_MODE_NATURAL);
#endif
    hr=ID2D1RenderTarget_EndDraw(render,NULL,NULL);
    if (hr!=S_OK) ExitProcess(hr);
#ifdef PROBE_BROWSER
    const D3D11_BOX patch={51,38,0,53,40,1};
    const DWORD data[]={0xff445500,0xff445501,0,0xff445503,0xff445504,0};
    ID3D11DeviceContext1_UpdateSubresource1((ID3D11DeviceContext1 *)immediate,
        (ID3D11Resource *)target,0,&patch,data,12,0,0);
#endif
    check_pixels(device,immediate,target,NULL);

    ID2D1SolidColorBrush_Release(brush);
    IDWriteTextFormat_Release(format);
    IDWriteFactory_Release(factory);
    ID2D1RenderTarget_Release(render);
    IDXGISurface_Release(surface);
    ID3D11Texture2D_Release(target);
    FreeLibrary(write);
    FreeLibrary(d2d);
}
#endif

#ifdef PROBE_BROWSER
static void check_texture_upload(ID3D11Device *device,ID3D11DeviceContext *ctx)
{
    D3D11_TEXTURE2D_DESC d={.Width=7,.Height=3,.MipLevels=1,.ArraySize=1,.Format=DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc={.Count=1},.Usage=D3D11_USAGE_STAGING,.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE};
    ID3D11Texture2D *upload,*sample,*readback;
    D3D11_MAPPED_SUBRESOURCE map;
    if (FAILED(ID3D11Device_CreateTexture2D(device,&d,NULL,&upload)) ||
        SUCCEEDED(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)upload,0,D3D11_MAP_READ,0,&map)) ||
        FAILED(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)upload,0,D3D11_MAP_WRITE,0,&map))) ExitProcess(211);
    for (UINT y=0;y<3;y++)
        for (UINT x=0;x<7;x++) ((DWORD *)((BYTE *)map.pData+map.RowPitch*y))[x]=0xff45a010+x+y*16;
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)upload,0);
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if (FAILED(ID3D11Device_CreateTexture2D(device,&d,NULL,&readback))) ExitProcess(212);
    d.CPUAccessFlags=0;
    d.Usage=D3D11_USAGE_DEFAULT;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(device,&d,NULL,&sample))) ExitProcess(213);
    ID3D11DeviceContext_CopySubresourceRegion(ctx,(ID3D11Resource *)sample,0,0,0,0,(ID3D11Resource *)upload,0,NULL);
    ID3D11Texture2D_Release(upload);
    ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)readback,(ID3D11Resource *)sample);
    if (FAILED(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)readback,0,D3D11_MAP_READ,0,&map))) ExitProcess(214);
    for (UINT y=0;y<3;y++)
        for (UINT x=0;x<7;x++)
            if (((DWORD *)((BYTE *)map.pData+map.RowPitch*y))[x]!=0xff45a010+x+y*16) ExitProcess(215);
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)readback,0);
    ID3D11Texture2D_Release(readback);
    ID3D11Texture2D_Release(sample);
    d.Format=DXGI_FORMAT_R32G8X24_TYPELESS;
    d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    ID3D11DepthStencilView *dsv;
    D3D11_DEPTH_STENCIL_VIEW_DESC depth={.Format=DXGI_FORMAT_D32_FLOAT_S8X24_UINT,
        .ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D};
    if (FAILED(ID3D11Device_CreateTexture2D(device,&d,NULL,&sample)) ||
        SUCCEEDED(ID3D11Device_CreateDepthStencilView(device,(ID3D11Resource *)sample,NULL,&dsv)) ||
        FAILED(ID3D11Device_CreateDepthStencilView(device,(ID3D11Resource *)sample,&depth,&dsv))) ExitProcess(216);
    ID3D11DeviceContext_ClearDepthStencilView(ctx,dsv,D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,0.5f,0x45);
    ID3D11DepthStencilView_GetDesc(dsv,&depth);
    ID3D11Texture2D_GetDesc(sample,&d);
    if (d.Format!=DXGI_FORMAT_R32G8X24_TYPELESS || depth.Format!=DXGI_FORMAT_D32_FLOAT_S8X24_UINT) ExitProcess(217);
    ID3D11DepthStencilView_Release(dsv);
    ID3D11Texture2D_Release(sample);
}

static void check_shader_slots(ID3D11Device *device,ID3D11DeviceContext *ctx)
{
    D3D11_TEXTURE2D_DESC desc={.Width=4,.Height=4,.MipLevels=1,.ArraySize=1,
        .Format=DXGI_FORMAT_B8G8R8A8_UNORM,.SampleDesc={.Count=1},
        .Usage=D3D11_USAGE_DEFAULT,.BindFlags=D3D11_BIND_SHADER_RESOURCE};
    ID3D11Texture2D *image;
    ID3D11ShaderResourceView *view,*read=NULL;
    static ID3D11ShaderResourceView *const empty[64]={0};
    ID3D11SamplerState *sampler,*state=NULL;
    D3D11_SAMPLER_DESC filtering={.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR,
        .AddressU=D3D11_TEXTURE_ADDRESS_CLAMP,.AddressV=D3D11_TEXTURE_ADDRESS_CLAMP,
        .AddressW=D3D11_TEXTURE_ADDRESS_CLAMP,.ComparisonFunc=D3D11_COMPARISON_NEVER,.MaxLOD=100};
    if (FAILED(ID3D11Device_CreateTexture2D(device,&desc,NULL,&image)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(device,(ID3D11Resource *)image,NULL,&view)) ||
        FAILED(ID3D11Device_CreateSamplerState(device,&filtering,&sampler))) ExitProcess(201);
    ID3D11DeviceContext_VSSetShaderResources(ctx,63,1,&view);
    ID3D11DeviceContext_CSSetShaderResources(ctx,127,1,&view);
    ID3D11DeviceContext_GSSetSamplers(ctx,15,1,&sampler);
    ID3D11ShaderResourceView_Release(view);
    ID3D11Texture2D_Release(image);
    ID3D11SamplerState_Release(sampler);
    ID3D11DeviceContext_VSGetShaderResources(ctx,63,1,&read);
    if (!read || read!=view) ExitProcess(202);
    ID3D11ShaderResourceView_Release(read);
    ID3D11DeviceContext_PSGetShaderResources(ctx,63,1,&read);
    if (read) ExitProcess(203);
    ID3D11DeviceContext_VSSetShaderResources(ctx,0,64,empty);
    ID3D11DeviceContext_VSGetShaderResources(ctx,63,1,&read);
    if (read) ExitProcess(204);
    ID3D11DeviceContext_CSGetShaderResources(ctx,127,1,&read);
    ID3D11DeviceContext_GSGetSamplers(ctx,15,1,&state);
    if (read!=view || state!=sampler) ExitProcess(205);
    ID3D11ShaderResourceView_Release(read);
    ID3D11SamplerState_Release(state);

    ID3D11Buffer *vertex;
    D3D11_BUFFER_DESC vertices={.ByteWidth=60,.BindFlags=D3D11_BIND_VERTEX_BUFFER,.Usage=D3D11_USAGE_DEFAULT};
    UINT data[15]={1,2,3},stride=20,offset=0;
    if (FAILED(ID3D11Device_CreateBuffer(device,&vertices,NULL,&vertex))) ExitProcess(206);
    ID3D11DeviceContext_UpdateSubresource(ctx,(ID3D11Resource *)vertex,0,NULL,data,0,0);
    ID3D11DeviceContext_IASetVertexBuffers(ctx,0,1,&vertex,&stride,&offset);
    ID3D11Buffer_Release(vertex);
    ID3D11DeviceContext_ClearState(ctx);
    ID3D11DeviceContext_CSGetShaderResources(ctx,127,1,&read);
    ID3D11DeviceContext_GSGetSamplers(ctx,15,1,&state);
    if (read || state) ExitProcess(207);
}

static void check_xaml_device(ID3D11Device *device)
{
    static const IID priority_id={0xf898b024,0xb5c8,0x42cd,{0xa1,0x4f,0xac,0x5a,0xdb,0xf4,0xbe,0x22}};
    static const IID dxgi2_id={0x05008617,0xfbfd,0x4051,{0xa7,0x90,0x14,0x48,0x84,0xb4,0xf6,0xa9}};
    static const IID thread_id={0x9b7e4e00,0x342c,0x4106,{0xa1,0x9f,0x4f,0x27,0x04,0xf6,0x89,0xf0}};
    struct priority_table {
        IUnknownVtbl base;
        HRESULT (WINAPI *set)(IUnknown *,INT);
        HRESULT (WINAPI *get)(IUnknown *,INT *);
    };
    static const IID device1_id={0xa04bfb29,0x08ef,0x43d6,{0xa4,0x9c,0xa9,0xbd,0xbd,0xcb,0xe6,0x86}};
    ID3D11Device1 *device1=NULL;
    ID3D11DeviceContext1 *context1=NULL;
    ID3DDeviceContextState *state=NULL;
    const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL actual=0;
    D3D11_FEATURE_DATA_D3D11_OPTIONS options;
    if (FAILED(ID3D11Device_QueryInterface(device,&device1_id,(void **)&device1)) ||
        FAILED(ID3D11Device1_CreateDeviceContextState(device1,0,levels,2,D3D11_SDK_VERSION,&device1_id,&actual,&state)) ||
        actual!=D3D_FEATURE_LEVEL_10_0 ||
        FAILED(ID3D11Device1_CheckFeatureSupport(device1,D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof(options)))) ExitProcess(97);
    ID3D11Device1_GetImmediateContext1(device1,&context1);
    if (!context1 || !state) ExitProcess(98);
    ID3DDeviceContextState *original=NULL,*restored=NULL;
    ID3D11DeviceContext1_SwapDeviceContextState(context1,state,&original);
    if (!original) ExitProcess(99);
    ID3D11DeviceContext1_SwapDeviceContextState(context1,original,&restored);
    if (restored!=state) ExitProcess(100);
    ID3DDeviceContextState_Release(restored);
    ID3DDeviceContextState_Release(original);
    ID3D11DeviceContext1_Release(context1);
    ID3DDeviceContextState_Release(state);
    ID3D11Device1_Release(device1);
    HRESULT hr;
    static const IID device4_iid={0x8992ab71,0x02e6,0x4b8d,{0xba,0x48,0xb0,0x56,0xdc,0xda,0x42,0xc4}};
    ID3D11Device4 *device4=NULL;
    hr=ID3D11Device_QueryInterface(device,&device4_iid,(void **)&device4);
    if (FAILED(hr)) ExitProcess(hr);
    if (!device4) ExitProcess(61);
    HANDLE removed=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!removed) ExitProcess(62);
    DWORD cookie=MAXDWORD;
    hr=ID3D11Device4_RegisterDeviceRemovedEvent(device4,removed,&cookie);
    if (FAILED(hr)) ExitProcess(hr);
    if (!cookie || cookie==MAXDWORD) ExitProcess(101);
    ID3D11Device4_UnregisterDeviceRemoved(device4,cookie);
    CloseHandle(removed);
    ID3D11Device4_Release(device4);

    IUnknown *hint=NULL;
    IDXGIDevice2 *dxgi=NULL;
    ID3D11Multithread *thread=NULL;
    if (FAILED(ID3D11Device_QueryInterface(device,&priority_id,(void **)&hint)) ||
        FAILED(IUnknown_QueryInterface(hint,&dxgi2_id,(void **)&dxgi)) ||
        FAILED(IDXGIDevice2_QueryInterface(dxgi,&thread_id,(void **)&thread))) ExitProcess(94);
    const struct priority_table *table=(const void *)hint->lpVtbl;
    INT priority=0;
    UINT latency=0;
    ID3D11Multithread_Enter(thread);
    if (FAILED(table->set(hint,1)) || FAILED(table->get(hint,&priority)) || priority!=1 ||
        FAILED(IDXGIDevice2_SetMaximumFrameLatency(dxgi,2)) ||
        FAILED(IDXGIDevice2_GetMaximumFrameLatency(dxgi,&latency)) || latency!=2) ExitProcess(95);
    ID3D11Multithread_Leave(thread);
    ID3D11Multithread_Release(thread);
    HMODULE module=LoadLibraryW(L"dxgi.dll");
    static const IID factory2_id={0x50c83a1c,0xe072,0x4c48,{0x87,0xb0,0x36,0x30,0xfa,0x36,0xa6,0xd0}};
    HRESULT (WINAPI *create)(REFIID,void **)=(void *)GetProcAddress(module,"CreateDXGIFactory1");
    IDXGIFactory2 *factory=NULL;
    HANDLE changed=CreateEventW(NULL,FALSE,FALSE,NULL);
    DWORD stereo=0,occlusion=0;
    if (!changed || !create || FAILED(create(&factory2_id,(void **)&factory)) ||
        FAILED(IDXGIFactory2_RegisterStereoStatusEvent(factory,changed,&stereo)) ||
        FAILED(IDXGIFactory2_RegisterOcclusionStatusEvent(factory,changed,&occlusion)) ||
        !stereo || !occlusion || stereo==occlusion || !CloseHandle(changed)) ExitProcess(131);
    IDXGIFactory2_UnregisterStereoStatus(factory,stereo);
    IDXGIFactory2_UnregisterOcclusionStatus(factory,occlusion);
    IDXGIAdapter1 *adapter=NULL;
    DXGI_ADAPTER_DESC1 desc;
    if (FAILED(IDXGIFactory2_EnumAdapters1(factory,0,&adapter)) ||
        FAILED(IDXGIAdapter1_GetDesc1(adapter,&desc))) ExitProcess(133);
    HMODULE win32u=LoadLibraryW(L"win32u.dll");
    typedef LONG (WINAPI *kmt_fn)(void *);
    kmt_fn open=(kmt_fn)GetProcAddress(win32u,"NtGdiDdDDIOpenAdapterFromLuid");
    kmt_fn query=(kmt_fn)GetProcAddress(win32u,"NtGdiDdDDIQueryAdapterInfo");
    kmt_fn close_adapter=(kmt_fn)GetProcAddress(win32u,"NtGdiDdDDICloseAdapter");
    struct {LUID luid;UINT handle;} args={desc.AdapterLuid};
    if (!open || !query || !close_adapter || open(&args) || !args.handle) ExitProcess(134);
    UINT value=0;
    struct {UINT handle,type;void *data;UINT size,reserved;} info={args.handle,13,&value,sizeof(value)};
    if (query(&info) || value!=3200) ExitProcess(135);
    info.type=15;
    if (query(&info) || value!=((desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)?5:1) ||
        close_adapter(&args.handle) || !query(&info)) ExitProcess(136);
    IDXGIAdapter1_Release(adapter);
    IDXGIFactory2_Release(factory);
    HANDLE ready=CreateEventW(NULL,FALSE,FALSE,NULL);
    HRESULT signal=IDXGIDevice2_EnqueueSetEvent(dxgi,ready);
    if (FAILED(signal)) ExitProcess(signal);
    if (!ready ||
        WaitForSingleObject(ready,2000)!=WAIT_OBJECT_0 || !CloseHandle(ready)) ExitProcess(125);
    IDXGIDevice2_Release(dxgi);
    IUnknown_Release(hint);
}
#ifdef PROBE_DRAW
#include "browser-d3d11-draw.h"
#endif
void start(void)
{
    ID3D11Device *device=NULL;
    ID3D11DeviceContext *context=NULL;
    D3D_FEATURE_LEVEL level;
    const UINT creation=D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
    HRESULT hr=D3D11CreateDevice(NULL,D3D_DRIVER_TYPE_HARDWARE,NULL,creation,
            NULL,0,D3D11_SDK_VERSION,&device,&level,&context);
    if (FAILED(hr)) ExitProcess(hr);
    if (!device || !context) ExitProcess(80);
    if (ID3D11Device_GetFeatureLevel(device)!=level ||
        ID3D11Device_GetCreationFlags(device)!=creation) ExitProcess(91);
    check_xaml_device(device);
    check_shader_slots(device,context);
    check_texture_upload(device,context);
    ID3D11Device *compositor=NULL;
    ID3D11DeviceContext *secondary=NULL;
    const D3D_FEATURE_LEVEL offered[]={D3D_FEATURE_LEVEL_9_3,D3D_FEATURE_LEVEL_9_2,D3D_FEATURE_LEVEL_9_1};
    const UINT compositor_flags=creation|D3D11_CREATE_DEVICE_SINGLETHREADED|
        D3D11_CREATE_DEVICE_PREVENT_ALTERING_LAYER_SETTINGS_FROM_REGISTRY;
    hr=D3D11CreateDevice(NULL,D3D_DRIVER_TYPE_HARDWARE,NULL,compositor_flags,
            offered,3,D3D11_SDK_VERSION,&compositor,&level,&secondary);
    if (FAILED(hr)) ExitProcess(hr);
    if (!secondary || !compositor || compositor==device || level!=offered[0] ||
        ID3D11Device_GetFeatureLevel(compositor)!=level ||
        ID3D11Device_GetFeatureLevel(device)!=D3D_FEATURE_LEVEL_10_0) ExitProcess(132);
    static const IID device5_id={0x8ffde202,0xa0e7,0x45df,{0x9e,1,0xe8,0x37,0x80,0x1b,0x5e,0xa0}};
    static const IID context4_id={0x917600da,0xf58c,0x4c33,{0x98,0xd8,0x3e,0x15,0xb3,0x90,0xfa,0x24}};
    ID3D11Device5 *modern=NULL;
    ID3D11DeviceContext4 *modern_context=NULL;
    if (FAILED(ID3D11Device_QueryInterface(compositor,&device5_id,(void **)&modern)) ||
        FAILED(ID3D11DeviceContext_QueryInterface(secondary,&context4_id,(void **)&modern_context)))
        ExitProcess(137);
    UINT capabilities;
    const UINT required=D3D11_FORMAT_SUPPORT_TEXTURE2D|D3D11_FORMAT_SUPPORT_SHADER_SAMPLE|
        D3D11_FORMAT_SUPPORT_BLENDABLE|D3D11_FORMAT_SUPPORT_RENDER_TARGET;
    if (FAILED(ID3D11Device5_CheckFormatSupport(modern,DXGI_FORMAT_B8G8R8A8_UNORM,&capabilities)) ||
        (capabilities&required)!=required) ExitProcess(138);
    ID3D11DeviceContext4_Release(modern_context);
    ID3D11Device5_Release(modern);
    const UINT values[4]={1,2,3,4};
    D3D11_SUBRESOURCE_DATA init={values,0,0};
    D3D11_BUFFER_DESC constant={16,D3D11_USAGE_IMMUTABLE,D3D11_BIND_CONSTANT_BUFFER};
    ID3D11Buffer *constants=NULL;
    if (FAILED(ID3D11Device_CreateBuffer(compositor,&constant,&init,&constants))) ExitProcess(139);
    D3D11_BUFFER_DESC actual_desc;
    ID3D11Buffer_GetDesc(constants,&actual_desc);
    if (actual_desc.BindFlags!=D3D11_BIND_CONSTANT_BUFFER || actual_desc.ByteWidth!=16 ||
        actual_desc.Usage!=D3D11_USAGE_IMMUTABLE) ExitProcess(140);
    ID3D11Buffer_Release(constants);
#ifdef PROBE_D2D_TEXT
    check_shared_texture(device,compositor,DXGI_FORMAT_A8_UNORM);
    check_shared_texture(device,compositor,DXGI_FORMAT_B8G8R8A8_UNORM);
#endif
    check_readback(compositor,secondary);
    ID3D11DeviceContext_Release(secondary);
    ID3D11Device_Release(compositor);
    check_readback(device,context);
#ifdef PROBE_D2D_TEXT
    check_d2d_text(device,context);
#endif
#ifdef PROBE_DRAW
    check_draw(device,context);
#endif
    ID3D11DeviceContext_Release(context);
    ID3D11Device_Release(device);
    ExitProcess(42);
}
#else
void start(void)
{
    static const D3D_FEATURE_LEVEL levels[]={
        D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,D3D_FEATURE_LEVEL_9_3,D3D_FEATURE_LEVEL_9_2,D3D_FEATURE_LEVEL_9_1,
    };
    /* The Windows host enables the guest WARP profile for an unpackaged
     * probe when it resolves the actual system driver module. */
    HMODULE warp=load_system_library(L"d3d10warp.dll");
    if (!warp) ExitProcess(49);
    HMODULE dxgi=load_system_library(L"dxgi.dll");
    if (!dxgi) ExitProcess(50);
    HMODULE d3d=load_system_library(L"d3d11.dll");
    if (!d3d) ExitProcess(52);
    PFN_D3D11_CREATE_DEVICE create=(void *)GetProcAddress(d3d,"D3D11CreateDevice");
    if (!create) ExitProcess(53);

    IDXGIAdapter1 *adapter=find_warp_adapter(dxgi);
    const UINT flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    ID3D11Device *device=NULL;
    ID3D11DeviceContext *context=NULL;
    D3D_FEATURE_LEVEL level=0;
    HRESULT hr=create((IDXGIAdapter *)adapter,D3D_DRIVER_TYPE_UNKNOWN,
                      NULL,flags,levels,ARRAYSIZE(levels),D3D11_SDK_VERSION,
                      &device,&level,&context);
    IDXGIAdapter1_Release(adapter);
    if (FAILED(hr)) ExitProcess(hr);
    if (!device || !context || ID3D11Device_GetFeatureLevel(device)!=level) ExitProcess(54);

    static const IID device4_iid={0x8992ab71,0x02e6,0x4b8d,{0xba,0x48,0xb0,0x56,0xdc,0xda,0x42,0xc4}};
    ID3D11Device4 *device4=NULL;
    hr=ID3D11Device_QueryInterface(device,&device4_iid,(void **)&device4);
    if (FAILED(hr)) ExitProcess(hr);
    if (!device4) ExitProcess(61);
    HANDLE removed=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!removed) ExitProcess(62);
    DWORD cookie=MAXDWORD;
    hr=ID3D11Device4_RegisterDeviceRemovedEvent(device4,removed,&cookie);
    if (FAILED(hr)) ExitProcess(hr);
    if (cookie==MAXDWORD || WaitForSingleObject(removed,0)!=WAIT_TIMEOUT) ExitProcess(63);

#ifdef PROBE_READBACK
    check_readback(device,context);
#endif
#ifdef PROBE_DCOMP_FACTORY
    extern void check_surface_factory(ID3D11Device *,ID3D11DeviceContext *);
    check_surface_factory(device,context);
#endif
#ifdef PROBE_D2D_TEXT
    check_d2d_text(device,context);
#endif
    if (ID3D11Device_GetDeviceRemovedReason(device)!=S_OK ||
        WaitForSingleObject(removed,0)!=WAIT_TIMEOUT) ExitProcess(64);
    ID3D11Device4_UnregisterDeviceRemoved(device4,cookie);
    ID3D11Device4_Release(device4);
    if (!SetEvent(removed) || WaitForSingleObject(removed,0)!=WAIT_OBJECT_0 || !CloseHandle(removed))
        ExitProcess(65);
    ID3D11DeviceContext_Release(context);
    ID3D11Device_Release(device);
    FreeLibrary(d3d);
    FreeLibrary(dxgi);
    FreeLibrary(warp);
    for (UINT i=0;i<ARRAYSIZE(levels);i++)
        if (levels[i]==level) ExitProcess(42);
    ExitProcess(55);
}


#endif
