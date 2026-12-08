/* One bounded canonical task-dialog fixture link. This does not implement
 * HTML/SysLink parsing, entities, navigation, or link policy. Input is the
 * authored guest's own readable NUL-terminated UTF-16, with WCHAR==16 bits. */
#define WARNING_BODY_MAX 78
#define WARNING_LINK_INPUT_MAX 256
#define WARNING_HREF_MAX 128
struct warning_link {
    unsigned first, past;
    WCHAR href[WARNING_HREF_MAX+1];
};

static BOOL wide_prefix(const WCHAR *text,const WCHAR *prefix)
{
    for(;*prefix;prefix++,text++) if(*text!=*prefix) return FALSE;
    return TRUE;
}

static BOOL warning_label_char(WCHAR ch)
{
    return ch>=0x20 && ch<=0xff && (ch<0x7f || ch>=0xa0) &&
        ch!=L'<' && ch!=L'>' && ch!=L'&';
}

static BOOL parse_warning_link(WCHAR *out,struct warning_link *link,const WCHAR *source)
{
    if((ULONG_PTR)source<=0xffff) return FALSE;
    unsigned size=0;
    while(size<WARNING_LINK_INPUT_MAX && source[size]) ++size;
    if(!size || size==WARNING_LINK_INPUT_MAX) return FALSE;
    unsigned used=0,offset=0;
    BOOL found=FALSE;
    while(offset<size) {
        if(source[offset]!=L'<') {
            if(used==WARNING_BODY_MAX || !warning_label_char(source[offset])) return FALSE;
            out[used++]=source[offset++];
            continue;
        }
        if(found || !wide_prefix(source+offset,L"<a href=\"")) return FALSE;
        found=TRUE;
        offset+=9;
        unsigned href_size=0;
        while(offset<size && source[offset]!=L'"') {
            const WCHAR ch=source[offset++];
            if(href_size==WARNING_HREF_MAX || ch<0x21 || ch>0xff ||
               (ch>=0x7f && ch<0xa0) || ch==L'<' || ch==L'>' ||
               ch==L'\'' || ch==L'&' || ch==L'\\') return FALSE;
            link->href[href_size++]=ch;
        }
        if(!href_size || offset>=size || !wide_prefix(source+offset,L"\">")) return FALSE;
        link->href[href_size]=0;
        offset+=2;
        link->first=used;
        BOOL has_label=FALSE;
        while(offset<size && source[offset]!=L'<') {
            if(used==WARNING_BODY_MAX || !warning_label_char(source[offset])) return FALSE;
            if(source[offset]!=L' ' && source[offset]!=0xa0) has_label=TRUE;
            out[used++]=source[offset++];
        }
        if(!has_label || offset>=size || !wide_prefix(source+offset,L"</a>")) return FALSE;
        offset+=4;
        link->past=used;
    }
    if(!used) return FALSE;
    out[used]=0;
    return TRUE;
}
