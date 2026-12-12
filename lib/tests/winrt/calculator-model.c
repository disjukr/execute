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

void WINAPI CoHandlePriorityEventsFromMessagePump(void)
{
    BOOL launched=RoIsASTAWorkScheduledAtPriorityOrHigher(0);
    dispatch_priority_events();
    if (!launched) return;
    static const WCHAR name[]=L"CalculatorApp.ViewModel.StandardCalculatorViewModel";
    HSTRING id=NULL;
    IInspectable *instance=NULL;
    IUnknown *model=NULL;
    HRESULT hr=WindowsCreateString(name,ARRAYSIZE(name)-1,&id);
    if (SUCCEEDED(hr)) hr=RoActivateInstance(id,&instance);
    if (SUCCEEDED(hr)) hr=IUnknown_QueryInterface((IUnknown *)instance,&model_iid,(void **)&model);
    if (SUCCEEDED(hr)) hr=exercise_model(model);
    if (model) IUnknown_Release(model);
    if (instance) IUnknown_Release((IUnknown *)instance);
    WindowsDeleteString(id);
    if (FAILED(hr)) ExitProcess(hr);
}
