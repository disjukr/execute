/* XAML's TextAnalysis_SetLocaleNameList queries a private interface. Keep
 * IUnknown identity with the parent format. Wine shapes with one locale per
 * text range, so resolve the primary name from the language list here. */
static const GUID locale_iid = {0x28d5197f,0x3940,0x4535,{0xb3,0x15,0xe3,0x27,0xe1,0x3d,0x84,0x5b}};

static IDWriteTextFormat3 *owner_format(IUnknown *self)
{
    return &CONTAINING_RECORD(self, struct dwrite_textformat, locale_iface)->IDWriteTextFormat3_iface;
}

static HRESULT WINAPI locale_query(IUnknown *self, REFIID iid, void **out)
{
    return IDWriteTextFormat3_QueryInterface(owner_format(self), iid, out);
}

static ULONG WINAPI locale_addref(IUnknown *self)
{
    return IDWriteTextFormat3_AddRef(owner_format(self));
}

static ULONG WINAPI locale_release(IUnknown *self)
{
    return IDWriteTextFormat3_Release(owner_format(self));
}

static HRESULT WINAPI locale_unsupported(IUnknown *self) { return E_NOTIMPL; }

static HRESULT WINAPI set_locale_list(IUnknown *self, const WCHAR *names)
{
    struct dwrite_textformat_data *format = &impl_from_IDWriteTextFormat3(owner_format(self))->format;
    WCHAR *primary;
    UINT32 length = 0;
    if (!names) return E_INVALIDARG;
    while (names[length] && names[length] != L';' && names[length] != L',')
        if (++length >= LOCALE_NAME_MAX_LENGTH) return E_INVALIDARG;
    if (!length) return S_OK;
    if (!(primary = calloc(length + 1, sizeof(*primary)))) return E_OUTOFMEMORY;
    memcpy(primary, names, length * sizeof(*primary));
    wcslwr(primary);
    free(format->locale);
    format->locale = primary;
    format->locale_len = length;
    return S_OK;
}

static const struct {
    IUnknownVtbl base;
    HRESULT (WINAPI *reserved[8])(IUnknown *);
    HRESULT (WINAPI *set_names)(IUnknown *, const WCHAR *);
} locale_vtbl = {
    {locale_query, locale_addref, locale_release},
    {locale_unsupported, locale_unsupported, locale_unsupported, locale_unsupported,
     locale_unsupported, locale_unsupported, locale_unsupported, locale_unsupported},
    set_locale_list
};
