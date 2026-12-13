/* Test-only replacement for the guest COM module. Dispatch the actual
 * application launch first, then exercise the registered calculator model
 * on its own UI apartment. Never included in the distributed runtime. */
#define CoHandlePriorityEventsFromMessagePump dispatch_priority_events
#include "combase.c"
#undef CoHandlePriorityEventsFromMessagePump

/* CalculatorApp.ViewModel.winmd, Windows Calculator 11.2607.
 * __IStandardCalculatorViewModelPublicNonVirtuals derives from IInspectable.
 * A changed interface ID should fail QI before we call any model methods. */
static const IID model_iid={0x602897c8,0x5c10,0x31d3,{0xb3,0xa7,0xe0,0x85,0xf5,0xa1,0x19,0x6a}};
enum { get_display_value=7, send_command=79, set_calculator_type=93 };
enum { clear_all=81, multiply=92, add=93, equals=121, two=132, three=133, six=136, seven=137 };
typedef HRESULT (WINAPI *command_fn)(IUnknown *,INT32);
typedef HRESULT (WINAPI *display_fn)(IUnknown *,HSTRING *);

static HRESULT exercise_model(IUnknown *model)
{
    void *const *methods=(void *const *)model->lpVtbl;
    HRESULT hr=((command_fn)methods[set_calculator_type])(model,0);
    static const INT32 inputs[]={clear_all,six,multiply,seven,equals,clear_all,two,add,three,equals};
    for (unsigned i=0;SUCCEEDED(hr) && i<ARRAYSIZE(inputs);++i) {
        hr=((command_fn)methods[send_command])(model,inputs[i]);
        if (FAILED(hr)) break;
        HSTRING value=NULL;
        hr=((display_fn)methods[get_display_value])(model,&value);
        if (SUCCEEDED(hr)) {
            static const WCHAR prefix[]=L"Calculator display ";
            WCHAR line[96];
            UINT32 n=0;
            const WCHAR *text=WindowsGetStringRawBuffer(value,&n);
            const UINT32 offset=ARRAYSIZE(prefix)-1;
            for (UINT32 j=0;j<offset;++j) line[j]=prefix[j];
            if (n>=ARRAYSIZE(line)-offset) hr=E_BOUNDS;
            else {
                for (UINT32 j=0;j<n;++j) line[offset+j]=text[j];
                line[offset+n]=0;
                OutputDebugStringW(line);
            }
        }
        WindowsDeleteString(value);
    }
    return hr;
}

/* A resize makes XAML query the current orientation. The desktop has
 * one unrotated monitor, including when shell layout data is absent. */
static HRESULT check_display_orientation(void)
{
    static const WCHAR name[]=L"Windows.Graphics.Display.DisplayInformation";
    HSTRING id=NULL;
    IInspectable *factory=NULL,*info=NULL;
    HRESULT hr=WindowsCreateString(name,ARRAYSIZE(name)-1,&id);
    if (SUCCEEDED(hr)) hr=RoGetActivationFactory(id,&display_statics_id,(void **)&factory);
    if (SUCCEEDED(hr)) hr=((const struct display_static_methods *)factory->lpVtbl)->view(factory,&info);
    if (SUCCEEDED(hr) && !info) hr=E_UNEXPECTED;
    if (SUCCEEDED(hr)) {
        const struct display_info_methods *methods=(const void *)info->lpVtbl;
        INT orientation=0;
        FLOAT dpi=0;
        unsigned screen[2];
        if (!GuiRequest(NULL,GUI_SCREEN_DIMENSION,SCREEN_DIMENSION_SNAPSHOT,screen) ||
            methods->current(info,&orientation) || orientation!=(screen[0]>=screen[1] ? 1 : 2) ||
            methods->logical(info,&dpi) || !(dpi>0)) hr=E_UNEXPECTED;
    }
    if (info) IInspectable_Release(info);
    if (factory) IInspectable_Release(factory);
    WindowsDeleteString(id);
    return hr;
}

/* Standard mode checks CompactOverlay before creating the view model.
 * Exercise the public ABI on the package's real CoreWindow. */
static HRESULT check_view_modes(void)
{
    static const IID statics2={0xaf338ae5,0xcf64,0x423c,{0x85,0xe5,0xf3,0xe7,0x24,0x48,0xfb,0x23}};
    static const IID view4={0x15e5cbec,0x9e0f,0x46b5,{0xbc,0x3f,0x9b,0xf6,0x53,0xe7,0x4b,0x5e}};
    IInspectable *statics=NULL,*view=NULL,*modes=NULL;
    HSTRING id=NULL;
    HRESULT hr=WindowsCreateString(app_view_name,ARRAYSIZE(app_view_name)-1,&id);
    if (SUCCEEDED(hr)) hr=RoGetActivationFactory(id,&statics2,(void **)&statics);
    if (SUCCEEDED(hr)) {
        HRESULT (WINAPI *current)(IInspectable *,IInspectable **)=(void *)((void **)statics->lpVtbl)[6];
        hr=current(statics,&view);
    }
    if (SUCCEEDED(hr)) hr=IInspectable_QueryInterface(view,&view4,(void **)&modes);
    if (SUCCEEDED(hr)) {
        HRESULT (WINAPI *mode)(IInspectable *,INT *)=(void *)((void **)modes->lpVtbl)[6];
        HRESULT (WINAPI *supports)(IInspectable *,INT,BYTE *)=(void *)((void **)modes->lpVtbl)[7];
        INT value=-1;
        BYTE allowed=0;
        if (mode(modes,&value) || value || supports(modes,0,&allowed) || !allowed ||
            supports(modes,1,&allowed) || allowed || supports(modes,1,NULL)!=E_POINTER) hr=E_UNEXPECTED;
    }
    if (SUCCEEDED(hr)) {
        static const IID interop={0xc446fb5d,0x4793,0x4896,{0xa8,0xe2,0xbe,0x57,0xa8,0xbb,0x0f,0x50}};
        IInspectable *lookup=NULL;
        hr=IInspectable_QueryInterface(statics,&interop,(void **)&lookup);
        if (SUCCEEDED(hr)) {
            HRESULT (WINAPI *for_window)(IInspectable *,IInspectable *,INT *)=(void *)((void **)lookup->lpVtbl)[6];
            INT value=0;
            if (for_window(lookup,guest_core_window,&value) || !value ||
                for_window(lookup,view,&value)!=E_INVALIDARG || value) hr=E_UNEXPECTED;
            IInspectable_Release(lookup);
        }
    }
    if (modes) IInspectable_Release(modes);
    if (view) IInspectable_Release(view);
    if (statics) IInspectable_Release(statics);
    WindowsDeleteString(id);
    return SUCCEEDED(hr) ? check_display_orientation() : hr;
}

void WINAPI CoHandlePriorityEventsFromMessagePump(void)
{
    BOOL launched=RoIsASTAWorkScheduledAtPriorityOrHigher(0);
    dispatch_priority_events();
    if (!launched) return;
    static const WCHAR name[]=L"CalculatorApp.ViewModel.StandardCalculatorViewModel";
    HSTRING id=NULL;
    IInspectable *instance=NULL;
    IUnknown *model=NULL;
    HRESULT hr=check_view_modes();
    if (SUCCEEDED(hr)) hr=WindowsCreateString(name,ARRAYSIZE(name)-1,&id);
    if (SUCCEEDED(hr)) hr=RoActivateInstance(id,&instance);
    if (SUCCEEDED(hr)) hr=IUnknown_QueryInterface((IUnknown *)instance,&model_iid,(void **)&model);
    if (SUCCEEDED(hr)) hr=exercise_model(model);
    if (model) IUnknown_Release(model);
    if (instance) IUnknown_Release((IUnknown *)instance);
    WindowsDeleteString(id);
    if (FAILED(hr)) ExitProcess(hr);
}
