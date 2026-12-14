    struct dwrite_fontset *set = impl_from_IDWriteFontSet3(iface);
    if (!reference) return E_INVALIDARG;
    *reference = NULL;
    if (index >= set->count) return E_INVALIDARG;
    return create_fontfacereference(set->factory, set->entries[index]->file, set->entries[index]->face_index,
            set->entries[index]->simulations, NULL, 0, reference);
