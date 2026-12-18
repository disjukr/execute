/* Keep public table reads and custom streams on Wine's full-table path.
 * For local font metadata, check that the entire table is in the file
 * before using its header. */
extern BOOL local_table_fits(IDWriteFontFileStream *, UINT32, UINT32);
#define TABLE_PRESENCE_ONLY (~(UINT32)0)

static HRESULT read_table_fragment(IDWriteFontFileStream *stream, UINT32 tag,
        UINT32 offset, UINT32 length, UINT32 prefix, const void **data, void **context, UINT32 *size)
{
    UINT32 bytes = length;
    HRESULT hr;

    /* The directory already establishes presence for a validated local
     * extent. A custom loader still controls whether the table can be read. */
    if (prefix == TABLE_PRESENCE_ONLY && local_table_fits(stream, offset, length))
    {
        if (size) *size = length;
        return S_OK;
    }
    if (prefix && prefix < length && local_table_fits(stream, offset, length))
        bytes = prefix;
    if (size) *size = bytes;
    hr = IDWriteFontFileStream_ReadFileFragment(stream, data, offset, bytes, context);

    /* The symbol-font test only uses the encoding directory. Expand the
     * first read if there are more records, within the declared length. */
    if (SUCCEEDED(hr) && tag == MS_CMAP_TAG && bytes >= sizeof(struct cmap_header) && bytes < length)
    {
        const struct cmap_header *header = *data;
        UINT32 needed = FIELD_OFFSET(struct cmap_header, tables) +
                GET_BE_WORD(header->num_tables) * sizeof(struct cmap_encoding_record);
        if (needed > bytes)
        {
            IDWriteFontFileStream_ReleaseFileFragment(stream, *context);
            *data = NULL;
            *context = NULL;
            bytes = min(needed, length);
            if (size) *size = bytes;
            hr = IDWriteFontFileStream_ReadFileFragment(stream, data, offset, bytes, context);
        }
    }
    return hr;
}

/* The TTC header fragment only includes the first offset. A stream need
 * not return any more than the requested bytes. */
static HRESULT read_ttc_offset(const struct file_stream_desc *desc, const struct ttc_header *header,
        UINT32 *offset)
{
    const UINT32 *entry;
    void *context;
    HRESULT hr;

    if (!desc->face_index)
    {
        *offset = GET_BE_DWORD(header->offsets[0]);
        return S_OK;
    }
    hr = IDWriteFontFileStream_ReadFileFragment(desc->stream, (const void **)&entry,
            FIELD_OFFSET(struct ttc_header, offsets) + (UINT64)desc->face_index * sizeof(*entry),
            sizeof(*entry), &context);
    if (SUCCEEDED(hr))
    {
        *offset = GET_BE_DWORD(*entry);
        IDWriteFontFileStream_ReleaseFileFragment(desc->stream, context);
    }
    return hr;
}

static HRESULT read_font_table(const struct file_stream_desc *desc, UINT32 tag, const void **data,
        void **context, UINT32 *size, BOOL *found, UINT32 prefix);

HRESULT opentype_try_get_font_table(const struct file_stream_desc *desc, UINT32 tag, const void **data,
        void **context, UINT32 *size, BOOL *found)
{
    return read_font_table(desc, tag, data, context, size, found, 0);
}

static HRESULT read_table_prefix(const struct file_stream_desc *desc, UINT32 tag,
        struct dwrite_fonttable *table, UINT32 prefix)
{
    return read_font_table(desc, tag, (const void **)&table->data, &table->context,
            &table->size, &table->exists, prefix);
}

static void read_cmap_directory(const struct file_stream_desc *desc, struct dwrite_fonttable *table)
{
    read_table_prefix(desc, MS_CMAP_TAG, table, FIELD_OFFSET(struct cmap_header, tables) +
            16 * sizeof(struct cmap_encoding_record));
}
