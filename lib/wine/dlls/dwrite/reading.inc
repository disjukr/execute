/* XAML's TextAnalysis_GetContentReadingDirection extension is a separate
 * IUnknown interface. Its first method does not have AnalyzeScript's ABI. */
static const GUID reading_iid = {0xb7e6163e,0x7f46,0x43b4,{0x84,0xb3,0xe4,0xe6,0x24,0x9c,0x36,0x5e}};

static HRESULT WINAPI reading_query(IUnknown *self, REFIID iid, void **out)
{
    return IDWriteTextAnalyzer2_QueryInterface(get_text_analyzer(), iid, out);
}

static ULONG WINAPI reading_addref(IUnknown *self) { return 2; }
static ULONG WINAPI reading_release(IUnknown *self) { return 1; }

static HRESULT WINAPI content_direction(IUnknown *self, IDWriteTextAnalysisSource *source,
        UINT32 pos, UINT32 length, DWRITE_READING_DIRECTION *direction, BOOL *ambiguous)
{
    UINT32 level = 0, high = 0;
    if (!source || !direction || !ambiguous || pos + length < pos) return E_INVALIDARG;
    *direction = DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
    *ambiguous = TRUE;
    while (length)
    {
        const WCHAR *text;
        UINT32 count;
        HRESULT hr = IDWriteTextAnalysisSource_GetTextAtPosition(source, pos, &text, &count);
        if (FAILED(hr)) return hr;
        if (!text || !count) break;
        count = min(count, length);
        for (UINT32 i = 0; i < count; ++i)
        {
            UINT32 c = text[i];
            if (high && c >= 0xdc00 && c <= 0xdfff)
                c = 0x10000 + ((high - 0xd800) << 10) + (c - 0xdc00);
            high = 0;
            if (c >= 0xd800 && c <= 0xdbff) { high = c; continue; }
            if (c >= 0xdc00 && c <= 0xdfff) continue;
            /* Unicode bidi P2: skip the contents of directional isolates. */
            if (c >= 0x2066 && c <= 0x2068) { ++level; continue; }
            if (c == 0x2069 && level) { --level; continue; }
            if (level) continue;
            switch (get_table_entry_32(bidi_direction_table, c))
            {
            case 1: /* L */
                *ambiguous = FALSE;
                return S_OK;
            case 2: /* R */
            case 5: /* AL */
                *direction = DWRITE_READING_DIRECTION_RIGHT_TO_LEFT;
                *ambiguous = FALSE;
                return S_OK;
            }
        }
        pos += count;
        length -= count;
    }
    return S_OK;
}

static const struct {
    IUnknownVtbl base;
    HRESULT (WINAPI *direction)(IUnknown *, IDWriteTextAnalysisSource *, UINT32, UINT32,
            DWRITE_READING_DIRECTION *, BOOL *);
} reading_vtbl = {{reading_query, reading_addref, reading_release}, content_direction};
static IUnknown reading_interface = {&reading_vtbl.base};
