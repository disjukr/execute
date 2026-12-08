/* Private parser for a length-bounded authored standard DLGTEMPLATE.
 * Wire layout: pinned Wine user32/dialog.c DIALOG_ParseTemplate32 and
 * DIALOG_GetControl32. Never read or interpret caller structures in place.
 */
#include <stddef.h>
#include <stdint.h>

enum {
    dialog_template_limit=1024,
    dialog_template_caption_units=127,
    dialog_template_class_units=63,
    dialog_template_child=0x40000000u,
    dialog_template_visible=0x10000000u,
    dialog_template_tabstop=0x00010000u,
};

struct dialog_template_shape {
    uint16_t title[dialog_template_caption_units+1];
    uint16_t control_class[dialog_template_class_units+1];
    uint16_t control_title[dialog_template_caption_units+1];
    int16_t dialog[4],control[4];
    unsigned id;
    int visible;
};

struct dialog_template_reader {
    const unsigned char *bytes;
    size_t cursor,limit;
};

static int dialog_template_take(struct dialog_template_reader *r,unsigned width,uint32_t *out)
{
    if (width>r->limit-r->cursor) return 0;
    uint32_t n=0;
    for (unsigned i=0;i<width;i++) n|=(uint32_t)r->bytes[r->cursor+i]<<(i*8);
    r->cursor+=width;
    *out=n;
    return 1;
}

static int dialog_template_expect(struct dialog_template_reader *r,unsigned width,uint32_t expected)
{
    uint32_t value;
    return dialog_template_take(r,width,&value) && value==expected;
}

static int dialog_template_text(struct dialog_template_reader *r,uint16_t *out,unsigned max)
{
    uint32_t ch;
    for (unsigned i=0;i<=max;i++) {
        if (!dialog_template_take(r,2,&ch) || ch==0xffff) return 0;
        out[i]=ch;
        if (!ch) return 1;
    }
    return 0;
}

static int dialog_template_rectangle(struct dialog_template_reader *r,int16_t out[4])
{
    uint32_t word;
    for (unsigned i=0;i<4;i++) {
        if (!dialog_template_take(r,2,&word)) return 0;
        out[i]=(int16_t)(word<0x8000 ? (int32_t)word : (int32_t)word-0x10000);
    }
    return out[0]!=-32768 && out[2]>0 && out[3]>0;
}

static int parse_dialog_template(const void *bytes,size_t size,struct dialog_template_shape *out)
{
    static const uint16_t control_class[]={
        'E','x','e','c','u','t','e','T','e','m','p','l','a','t','e','P','a','g','e','C','o','n','t','r','o','l',0,
    };
    if (!bytes || !out || size>dialog_template_limit) return 0;
    struct dialog_template_reader r={bytes,0,size};
    uint32_t style,id;
    if (!dialog_template_take(&r,4,&style) || !(style&dialog_template_child) ||
        (style&~(dialog_template_child|dialog_template_visible)) ||
        !dialog_template_expect(&r,4,0) || !dialog_template_expect(&r,2,1) ||
        !dialog_template_rectangle(&r,out->dialog) ||
        !dialog_template_expect(&r,2,0) || /* no menu */
        !dialog_template_expect(&r,2,0) || /* system dialog class */
        !dialog_template_text(&r,out->title,dialog_template_caption_units)) return 0;
    out->visible=!!(style&dialog_template_visible);
    /* The first item begins on a DWORD boundary within an aligned resource.
     * Padding is not semantic and need not have a particular bit pattern. */
    const unsigned padding=(unsigned)(-r.cursor)&3;
    if (!dialog_template_take(&r,padding,&id) ||
        !dialog_template_expect(&r,4,dialog_template_child|dialog_template_visible|dialog_template_tabstop) ||
        !dialog_template_expect(&r,4,0) ||
        !dialog_template_rectangle(&r,out->control) ||
        !dialog_template_take(&r,2,&id) || !id || id==0xffff ||
        !dialog_template_text(&r,out->control_class,dialog_template_class_units)) return 0;
    for (unsigned i=0;i<sizeof(control_class)/sizeof(*control_class);i++)
        if (out->control_class[i]!=control_class[i]) return 0;
    out->id=id;
    if (!dialog_template_text(&r,out->control_title,dialog_template_caption_units) ||
        !dialog_template_expect(&r,2,0)) return 0; /* no custom creation data */
    return r.cursor==r.limit;
}
