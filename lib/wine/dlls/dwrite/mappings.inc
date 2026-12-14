    struct dwrite_fontfallback *from;
    struct fallback_data *data;
    struct fallback_locale *locale;

    if (!fallback || (const void *)fallback->lpVtbl != &fontfallbackvtbl) return E_INVALIDARG;
    from = impl_from_IDWriteFontFallback1((IDWriteFontFallback1 *)fallback);
    data = from->data.count == ~0u ? &system_fallback : &from->data;

    /* Reinsert in locale order. AddMapping takes copies of all strings and
     * ranges, retains collections and resolves explicit-collection priority. */
    LIST_FOR_EACH_ENTRY(locale, &data->locales, struct fallback_locale, entry)
    {
        for (size_t i = 0; i < locale->ranges.count; ++i)
        {
            const struct fallback_mapping *m = &data->mappings[locale->ranges.data[i]];
            HRESULT hr = fontfallbackbuilder_AddMapping(iface, m->ranges, m->ranges_count,
                    (const WCHAR **)m->families, m->families_count, m->collection, locale->name, NULL, m->scale);
            if (FAILED(hr)) return hr;
        }
    }
    return S_OK;
