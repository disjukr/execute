static ILanguageStatics language_statics;
static const WCHAR language_name[]=L"Windows.Globalization.Language";

static HRESULT language_metadata_iids(ULONG *count,IID **ids,const IID *base,const IID *extra)
{
    if (!count || !ids) return E_POINTER;
    *count=0;
    ULONG size=base==&IID_IActivationFactory ? 3 : 2;
    *ids=CoTaskMemAlloc(size*sizeof(**ids));
    if (!*ids) return E_OUTOFMEMORY;
    (*ids)[0]=*base;
    (*ids)[1]=*extra;
    if (size==3) (*ids)[2]=IID_ILanguageStatics;
    *count=size;
    return S_OK;
}

static HRESULT language_class_name(HSTRING *out)
{
    return WindowsCreateString(language_name,ARRAYSIZE(language_name)-1,out);
}

static HRESULT language_trust(TrustLevel *out)
{
    if (!out) return E_POINTER;
    *out=BaseTrust;
    return S_OK;
}

static HRESULT language_locale_string(const WCHAR *name,LCTYPE type,HSTRING *out)
{
    WCHAR text[256];
    if (!out) return E_POINTER;
    *out=NULL;
    int length=GetLocaleInfoEx(name,type,text,ARRAYSIZE(text));
    if (!length) return HRESULT_FROM_WIN32(GetLastError());
    --length;
    if (type==LOCALE_SSCRIPTS)
        for (int i=0;i<length;++i)
            if (text[i]==L';') {length=i;break;}
    return WindowsCreateString(text,length,out);
}

static HRESULT WINAPI language_activation_GetIids(IActivationFactory *self,ULONG *count,IID **ids)
{
    return language_metadata_iids(count,ids,&IID_IActivationFactory,&IID_ILanguageFactory);
}

static HRESULT WINAPI language_activation_GetRuntimeClassName(IActivationFactory *self,HSTRING *out)
{
    return language_class_name(out);
}

static HRESULT WINAPI language_activation_GetTrustLevel(IActivationFactory *self,TrustLevel *out)
{
    return language_trust(out);
}

static HRESULT WINAPI language_activation_ActivateInstance(IActivationFactory *self,IInspectable **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    return E_NOTIMPL;
}
