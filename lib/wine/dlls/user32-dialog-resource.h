/* Size-bounded DLGTEMPLATE and DLGTEMPLATEEX readers for the layouts in
 * Wine user32/dialog.c DIALOG_ParseTemplate32 and DIALOG_GetControl32. */
struct dialog_reader {
    const BYTE *bytes;
    SIZE_T size, offset;
    BOOL valid;
};

static DWORD dialog_read(struct dialog_reader *reader, UINT width)
{
    if (!reader->valid || width > reader->size - reader->offset) {
        reader->valid=FALSE;
        return 0;
    }
    DWORD value=0;
    for (UINT i=0;i<width;i++) value|=(DWORD)reader->bytes[reader->offset+i]<<(i*8);
    reader->offset+=width;
    return value;
}

static LPCWSTR dialog_read_string(struct dialog_reader *reader, BOOL ordinal)
{
    const WCHAR *string=(const WCHAR *)(reader->bytes+reader->offset);
    WORD lead=dialog_read(reader,2);
    if (ordinal && lead==0xffff) return MAKEINTRESOURCEW(dialog_read(reader,2));
    while (lead) lead=dialog_read(reader,2);
    return reader->valid ? string : NULL;
}

struct dialog_resource {
    LPCWSTR menu, class_name, title, face;
    DWORD style, ex;
    SHORT x,y,width,height,point_size;
    WORD count,weight;
    BYTE italic;
    BOOL extended;
};
struct dialog_control_resource {
    LPCWSTR class_name, title;
    const void *extra;
    DWORD style, ex, id;
    SHORT x,y,width,height;
};

static BOOL read_dialog_resource(struct dialog_reader *reader, struct dialog_resource *resource)
{
    const DWORD first=dialog_read(reader,4);
    resource->extended=first==0xffff0001;
    if (resource->extended) {
        dialog_read(reader,4); /* Help ID. */
        resource->ex=dialog_read(reader,4);
        resource->style=dialog_read(reader,4);
    } else {
        resource->style=first;
        resource->ex=dialog_read(reader,4);
    }
    resource->count=dialog_read(reader,2);
    resource->x=dialog_read(reader,2);
    resource->y=dialog_read(reader,2);
    resource->width=dialog_read(reader,2);
    resource->height=dialog_read(reader,2);
    resource->menu=dialog_read_string(reader,TRUE);
    resource->class_name=dialog_read_string(reader,TRUE);
    resource->title=dialog_read_string(reader,FALSE);
    if (resource->style&DS_SETFONT) {
        resource->point_size=dialog_read(reader,2);
        if (resource->point_size!=0x7fff) {
            if (resource->extended) {
                resource->weight=dialog_read(reader,2);
                resource->italic=dialog_read(reader,1);
                dialog_read(reader,1); /* Charset. Wine uses DEFAULT_CHARSET. */
            }
            resource->face=dialog_read_string(reader,FALSE);
        }
    }
    return reader->valid;
}

static BOOL read_dialog_control(struct dialog_reader *reader, BOOL extended, struct dialog_control_resource *item)
{
    dialog_read(reader,(4-reader->offset%4)%4);
    if (extended) {
        dialog_read(reader,4);
        item->ex=dialog_read(reader,4);
        item->style=dialog_read(reader,4);
    } else {
        item->style=dialog_read(reader,4);
        item->ex=dialog_read(reader,4);
    }
    item->x=dialog_read(reader,2);
    item->y=dialog_read(reader,2);
    item->width=dialog_read(reader,2);
    item->height=dialog_read(reader,2);
    item->id=dialog_read(reader,extended ? 4 : 2);
    item->class_name=dialog_read_string(reader,TRUE);
    item->title=dialog_read_string(reader,TRUE);
    item->extra=reader->bytes+reader->offset;
    WORD bytes=dialog_read(reader,2);
    if (bytes>reader->size-reader->offset || bytes%2) return FALSE;
    if (!bytes) item->extra=NULL;
    reader->offset+=bytes;
    return reader->valid;
}
