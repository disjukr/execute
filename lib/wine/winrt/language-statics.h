static HRESULT WINAPI language_statics_query(ILanguageStatics *self,REFIID iid,void **out)
{
    return IActivationFactory_QueryInterface(&language_factory.IActivationFactory_iface,iid,out);
}

static ULONG WINAPI language_statics_add(ILanguageStatics *self)
{
    return IUnknown_AddRef(&language_factory.IActivationFactory_iface);
}

static ULONG WINAPI language_statics_release(ILanguageStatics *self)
{
    return IUnknown_Release(&language_factory.IActivationFactory_iface);
}

static HRESULT WINAPI language_statics_ids(ILanguageStatics *self,ULONG *count,IID **ids)
{
    return language_metadata_iids(count,ids,&IID_IActivationFactory,&IID_ILanguageFactory);
}

static HRESULT WINAPI language_statics_name(ILanguageStatics *self,HSTRING *out)
{
    return language_class_name(out);
}

static HRESULT WINAPI language_statics_trust(ILanguageStatics *self,TrustLevel *out)
{
    return language_trust(out);
}

static HRESULT WINAPI language_well_formed(ILanguageStatics *self,HSTRING tag,BOOLEAN *out)
{
    if (!out) return E_POINTER;
    UINT32 length;
    const WCHAR *s=WindowsGetStringRawBuffer(tag,&length),*script=NULL;
    *out=tag_parts(s,length,&script);
    return S_OK;
}

static HRESULT WINAPI language_input(ILanguageStatics *self,HSTRING *out)
{
    /* With no separate guest keyboard profile, use the desktop locale. */
    return language_locale_string(LOCALE_NAME_USER_DEFAULT,LOCALE_SNAME,out);
}

static const struct ILanguageStaticsVtbl language_statics_vtbl={
    language_statics_query,language_statics_add,language_statics_release,
    language_statics_ids,language_statics_name,language_statics_trust,
    language_well_formed,language_input
};
static ILanguageStatics language_statics={&language_statics_vtbl};
