/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windows.Devices.Input.IKeyboardCapabilities queries the guest keyboard
 * layout, independent of the kind of physical keyboard used by the host. */
static const WCHAR keyboard_caps_name[]=L"Windows.Devices.Input.KeyboardCapabilities";
static const IID keyboard_caps_id={0x3a3f9b56,0x6798,0x4bbc,{0x83,0x3e,0x0f,0x34,0xb1,0x7c,0x65,0xff}};
static IInspectable keyboard_caps_factory;
struct keyboard_caps { IInspectable iface; LONG refs; };

static ULONG WINAPI keyboard_caps_addref(IInspectable *self)
{
    return self==&keyboard_caps_factory ? 2 : InterlockedIncrement(&((struct keyboard_caps *)self)->refs);
}
static ULONG WINAPI keyboard_caps_release(IInspectable *self)
{
    if (self==&keyboard_caps_factory) return 1;
    ULONG refs=InterlockedDecrement(&((struct keyboard_caps *)self)->refs);
    if (!refs) string_free(self);
    return refs;
}
static HRESULT WINAPI keyboard_caps_query(IInspectable *self,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!iid) return E_INVALIDARG;
    const IID *id=self==&keyboard_caps_factory ? &property_factory : &keyboard_caps_id;
    if (!agile_same_guid(iid,&agile_unknown) && !agile_same_guid(iid,&property_inspectable) &&
        !agile_same_guid(iid,&agile_marker) && !agile_same_guid(iid,id)) return E_NOINTERFACE;
    *out=self;
    keyboard_caps_addref(self);
    return S_OK;
}
static HRESULT WINAPI keyboard_caps_ids(IInspectable *self,ULONG *count,IID **out)
{
    if (!out || !count) return E_POINTER;
    *count=0;
    if (!(*out=CoTaskMemAlloc(sizeof(IID)))) return E_OUTOFMEMORY;
    **out=self==&keyboard_caps_factory ? property_factory : keyboard_caps_id;
    *count=1;
    return S_OK;
}
static HRESULT WINAPI keyboard_caps_class(IInspectable *self,HSTRING *out)
{
    return WindowsCreateString(keyboard_caps_name,ARRAYSIZE(keyboard_caps_name)-1,out);
}
static HRESULT WINAPI keyboard_present(IInspectable *self,INT32 *present)
{
    if (!present) return E_POINTER;
    *present=0;
    HMODULE user=LoadLibraryW(L"user32.dll");
    if (!user) return HRESULT_FROM_WIN32(GetLastError());
    INT (WINAPI *type)(INT)=(void *)GetProcAddress(user,"GetKeyboardType");
    if (type) *present=type(0)!=0;
    FreeLibrary(user);
    return type ? S_OK : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}
#define KEYBOARD_CAPS_BASE {keyboard_caps_query,keyboard_caps_addref,keyboard_caps_release,keyboard_caps_ids,keyboard_caps_class,compositor_trust}
static const struct { IInspectableVtbl base; __typeof__(&keyboard_present) present; }
    keyboard_caps_methods={KEYBOARD_CAPS_BASE,keyboard_present};
static HRESULT WINAPI keyboard_caps_activate(IInspectable *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    struct keyboard_caps *obj=string_alloc(sizeof(*obj));
    if (!obj) return E_OUTOFMEMORY;
    obj->iface.lpVtbl=&keyboard_caps_methods.base;
    obj->refs=1;
    *out=&obj->iface;
    return S_OK;
}
static const struct { IInspectableVtbl base; composition_create create; }
    keyboard_factory_methods={KEYBOARD_CAPS_BASE,keyboard_caps_activate};
static IInspectable keyboard_caps_factory={&keyboard_factory_methods.base};
#undef KEYBOARD_CAPS_BASE
