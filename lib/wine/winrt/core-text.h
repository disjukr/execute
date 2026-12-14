/* Based on Wine windows.ui.core.textinput/services.c and
 * windows.ui.text.core.idl. The guest editor owns the text. A context
 * records its selection and subscribes to input without opening a
 * connection to the host's desktop text service.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static const WCHAR text_services_name[]=L"Windows.UI.Text.Core.CoreTextServicesManager";
static const IID text_services_statics={0x1520a388,0xe2cf,0x4d65,{0xae,0xb9,0xb3,0x2d,0x86,0xfe,0x39,0xb9}};
static const IID text_services_id={0xc2507d83,0x6e0a,0x4a8a,{0xbd,0xf8,0x19,0x48,0x87,0x48,0x54,0xba}};
static const IID text_edit_id={0xbf6608af,0x4041,0x47c3,{0xb2,0x63,0xa9,0x18,0xeb,0x5e,0xae,0xf2}};
static const IID text_edit2_id={0xb1867dbb,0x083b,0x49e1,{0xb2,0x81,0x2b,0x35,0xd6,0x2b,0xf4,0x66}};
static const WCHAR text_constants_name[]=L"Windows.UI.Text.Core.CoreTextServicesConstants";
static const IID text_constants_id={0x91859a46,0xeccf,0x47a4,{0x8a,0xe7,0x09,0x8a,0x9c,0x6f,0xbb,0x15}};
static HRESULT WINAPI text_hidden_character(composition_member *part,WCHAR *out)
{
    if (!out) return E_POINTER;
    *out=0xf8fd;
    return S_OK;
}
static const void *const text_constants_methods[]={COMPOSITION_VALUE_METHODS,text_hidden_character};
static const IID private_edit_id={0x2f292ff4,0x823c,0x4a17,{0x9f,0xd5,0x18,0x8c,0x56,0xe2,0x52,0xf8}};
struct text_range { INT32 start,end; };
struct text_edit {
    struct site_input input;
    HSTRING name;
    composition_member settings;
    UINT scope,policy,edit_flags;
    BOOLEAN readonly,focused;
    struct text_range selection,modified;
    INT32 new_length;
    UINT layout_serial;
};
static void text_edit_destroy(composition_value *obj)
{
    struct text_edit *edit=(void *)obj;
    WindowsDeleteString(edit->name);
    site_input_destroy(obj);
}
static HRESULT WINAPI text_edit_get_name(composition_member *part,HSTRING *out)
{
    struct text_edit *edit=(void *)part->owner;
    return out ? WindowsDuplicateString(edit->name,out) : E_POINTER;
}
static HRESULT WINAPI text_edit_set_name(composition_member *part,HSTRING name)
{
    struct text_edit *edit=(void *)part->owner;
    HSTRING copy;
    HRESULT hr=WindowsDuplicateString(name,&copy);
    if (FAILED(hr)) return hr;
    WindowsDeleteString(edit->name);
    edit->name=copy;
    return S_OK;
}
#define TEXT_EDIT_PROPERTY(field,type) \
    static HRESULT WINAPI text_edit_get_##field(composition_member *part,type *out) \
    { if (!out) return E_POINTER; *out=((struct text_edit *)part->owner)->field; return S_OK; } \
    static HRESULT WINAPI text_edit_set_##field(composition_member *part,type value) \
    { ((struct text_edit *)part->owner)->field=value; return S_OK; }
TEXT_EDIT_PROPERTY(scope,UINT)
TEXT_EDIT_PROPERTY(readonly,BOOLEAN)
TEXT_EDIT_PROPERTY(policy,UINT)
#undef TEXT_EDIT_PROPERTY
static HRESULT WINAPI text_enter(composition_member *part)
{
    ((struct text_edit *)part->owner)->focused=TRUE;
    return S_OK;
}
static HRESULT WINAPI text_leave(composition_member *part)
{
    struct text_edit *edit=(void *)part->owner;
    edit->focused=FALSE;
    /* Subscribers can remove themselves or other callbacks. Walk the
     * original token range and hold a reference only while invoking. */
    value_retain(part);
    INT64 max=edit->input.token;
    while (max>0) {
        struct batch_listener *listener=edit->input.listeners[9];
        while (listener && listener->token>max) listener=listener->next;
        if (!listener) break;
        IUnknown *handler=listener->handler;
        max=listener->token-1;
        IUnknown_AddRef(handler);
        typedef HRESULT (WINAPI *invoke)(IUnknown *,IInspectable *,IInspectable *);
        ((invoke *)handler->lpVtbl)[3](handler,(IInspectable *)edit,NULL);
        IUnknown_Release(handler);
    }
    value_drop(part);
    return S_OK;
}
static HRESULT WINAPI text_modified(composition_member *part,struct text_range modified,INT32 length,
                                    struct text_range selection)
{
    struct text_edit *edit=(void *)part->owner;
    if (length<0) return E_INVALIDARG;
    edit->modified=modified;
    edit->new_length=length;
    edit->selection=selection;
    return S_OK;
}
static HRESULT WINAPI text_selected(composition_member *part,struct text_range selection)
{
    ((struct text_edit *)part->owner)->selection=selection;
    return S_OK;
}
static HRESULT WINAPI text_layout(composition_member *part)
{
    ++((struct text_edit *)part->owner)->layout_serial;
    return S_OK;
}
#define TEXT_EVENT(i) site_add_##i,site_remove_##i
static const void *const text_edit_methods[]={COMPOSITION_VALUE_METHODS,
    text_edit_get_name,text_edit_set_name,text_edit_get_scope,text_edit_set_scope,
    text_edit_get_readonly,text_edit_set_readonly,text_edit_get_policy,text_edit_set_policy,
    TEXT_EVENT(0),TEXT_EVENT(1),TEXT_EVENT(2),TEXT_EVENT(3),TEXT_EVENT(4),TEXT_EVENT(5),
    TEXT_EVENT(6),TEXT_EVENT(7),TEXT_EVENT(8),
    text_enter,text_leave,text_modified,text_selected,text_layout};
static const void *const text_edit2_methods[]={COMPOSITION_VALUE_METHODS,TEXT_EVENT(9)};
/* XAML sends the current prediction, spelling and multiline settings
 * through IPrivateEditContext on the same RichEdit context. */
static HRESULT WINAPI text_edit_settings(composition_member *part,UINT flags)
{
    ((struct text_edit *)part->owner)->edit_flags=flags;
    return S_OK;
}
static const void *const text_settings_methods[]={value_query,value_retain,value_drop,text_edit_settings};
static HRESULT WINAPI text_create_edit(composition_member *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    composition_value *obj=composition_new(sizeof(struct text_edit),L"Windows.UI.Text.Core.CoreTextEditContext",
                                           &text_edit_id,text_edit_methods,text_edit_destroy);
    *out=(IInspectable *)obj;
    if (!obj) return E_OUTOFMEMORY;
    obj->secondary=(composition_member){text_edit2_methods,obj,&text_edit2_id};
    obj->extra=&((struct text_edit *)obj)->settings;
    *obj->extra=(composition_member){text_settings_methods,obj,&private_edit_id};
    obj->extra_count=1;
    return S_OK;
}
static HRESULT WINAPI text_input_language(composition_member *part,ILanguage **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    WCHAR tag[LOCALE_NAME_MAX_LENGTH];
    int length=GetUserDefaultLocaleName(tag,ARRAYSIZE(tag));
    if (!length) return HRESULT_FROM_WIN32(GetLastError());
    HSTRING name;
    HRESULT hr=WindowsCreateString(tag,length-1,&name);
    if (FAILED(hr)) return hr;
    hr=language_factory_CreateLanguage(&language_factory.ILanguageFactory_iface,name,out);
    WindowsDeleteString(name);
    return hr;
}
static const void *const text_services_methods[]={COMPOSITION_VALUE_METHODS,
    text_input_language,TEXT_EVENT(0),text_create_edit};
#undef TEXT_EVENT
static HRESULT WINAPI text_services_for_view(composition_member *part,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=composition_new(sizeof(struct site_input),text_services_name,&text_services_id,
                         text_services_methods,site_input_destroy);
    return *out ? S_OK : E_OUTOFMEMORY;
}
static const void *const text_services_factory[]={COMPOSITION_VALUE_METHODS,text_services_for_view};
