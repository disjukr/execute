/* ICompositor and easing slots are from Wine's windows.ui.composition.idl. */
#include <inspectable.h>

typedef struct { FLOAT x,y; } easing_probe_point;

static void check_composition_easing(IInspectable *compositor)
{
    static const IID base_id={0x5145e356,0xbf79,0x4ea8,{0x8c,0xc2,0x6b,0x5b,0x47,0x2e,0x6c,0x9a}};
    static const IID linear_id={0x9400975a,0xc7a6,0x46b3,{0xac,0xf7,0x1a,0x26,0x8a,0x0a,0x11,0x7d}};
    static const IID cubic_id={0x32350666,0xc1e8,0x44f9,{0x96,0xb8,0xc9,0x8a,0xcf,0x0a,0xe6,0x98}};
    HRESULT (WINAPI *make_cubic)(IInspectable *,easing_probe_point,easing_probe_point,IInspectable **)=
        (void *)((void **)compositor->lpVtbl)[10];
    HRESULT (WINAPI *make_linear)(IInspectable *,IInspectable **)=
        (void *)((void **)compositor->lpVtbl)[17];
    const easing_probe_point first={0.25f,-0.5f},second={0.75f,1.5f};
    easing_probe_point point;
    IInspectable *linear,*cubic,*base,*typed;

    if (make_cubic(compositor,first,second,NULL)!=E_POINTER || make_linear(compositor,NULL)!=E_POINTER)
        ExitProcess(491);
    if (FAILED(make_linear(compositor,&linear)) || !linear ||
        FAILED(make_cubic(compositor,first,second,&cubic)) || !cubic || linear==cubic)
        ExitProcess(492);
    if (FAILED(linear->lpVtbl->QueryInterface(linear,&linear_id,(void **)&typed)) || !typed)
        ExitProcess(493);
    typed->lpVtbl->Release(typed);
    if (linear->lpVtbl->QueryInterface(linear,&cubic_id,(void **)&typed)!=E_NOINTERFACE || typed)
        ExitProcess(494);
    if (FAILED(cubic->lpVtbl->QueryInterface(cubic,&base_id,(void **)&base)) || !base ||
        FAILED(base->lpVtbl->QueryInterface(base,&cubic_id,(void **)&typed)) || !typed)
        ExitProcess(495);
    cubic->lpVtbl->Release(cubic);
    base->lpVtbl->Release(base);
    HRESULT (WINAPI *get_first)(IInspectable *,easing_probe_point *)=(void *)((void **)typed->lpVtbl)[6];
    HRESULT (WINAPI *get_second)(IInspectable *,easing_probe_point *)=(void *)((void **)typed->lpVtbl)[7];
    if (get_first(typed,NULL)!=E_POINTER || FAILED(get_first(typed,&point)) ||
        point.x!=first.x || point.y!=first.y)
        ExitProcess(496);
    if (FAILED(get_second(typed,&point)) || point.x!=second.x || point.y!=second.y)
        ExitProcess(497);
    typed->lpVtbl->Release(typed);
    linear->lpVtbl->Release(linear);
}
