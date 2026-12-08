#include <assert.h>
#include <string.h>
#include "../../wine/dlls/user32-dialog-template.h"

static unsigned char bytes[dialog_template_limit+1];
static size_t used;

static void write_word(unsigned n)
{
    bytes[used++]=n;
    bytes[used++]=n>>8;
}

static void write_dword(unsigned n)
{
    write_word(n);
    write_word(n>>16);
}

static void text(const char *ascii)
{
    while (*ascii) write_word((unsigned char)*ascii++);
    write_word(0);
}

int main(void)
{
    struct dialog_template_shape result;
    write_dword(dialog_template_child);
    write_dword(0);
    write_word(1);
    write_word(2); write_word(-3); write_word(80); write_word(45);
    write_word(0); write_word(0);
    text("A");
    while (used%4) bytes[used++]=0x5a;
    const size_t item=used;
    write_dword(dialog_template_child|dialog_template_visible|dialog_template_tabstop);
    write_dword(0);
    write_word(5); write_word(7); write_word(20); write_word(13);
    write_word(0x482);
    const size_t class_pos=used;
    text("ExecuteTemplatePageControl");
    text("Test");
    write_word(0);
    assert(parse_dialog_template(bytes,used,&result));
    assert(!result.visible && result.id==0x482 && result.dialog[1]==-3 && result.control[2]==20);
    assert(result.title[0]=='A' && result.control_title[3]=='t');
    for (size_t size=0;size<used;size++) assert(!parse_dialog_template(bytes,size,&result));
    assert(!parse_dialog_template(bytes,used+1,&result));
    assert(!parse_dialog_template(bytes,sizeof(bytes),&result));
    assert(!parse_dialog_template(NULL,used,&result));
    assert(!parse_dialog_template(bytes,used,NULL));
    bytes[0]=0x40; /* DS_SETFONT out of scope */
    assert(!parse_dialog_template(bytes,used,&result));
    bytes[0]=0;
    bytes[8]=2; /* unsupported multiple items */
    assert(!parse_dialog_template(bytes,used,&result));
    bytes[8]=1;
    bytes[item+2]=0; /* missing WS_TABSTOP */
    assert(!parse_dialog_template(bytes,used,&result));
    bytes[item+2]=1;
    bytes[class_pos]='N';
    assert(!parse_dialog_template(bytes,used,&result));
    bytes[class_pos]='E';
    bytes[used-2]=2; /* unsupported creation data, no accidental short read */
    assert(!parse_dialog_template(bytes,used,&result));
    bytes[used-2]=0;
    assert(parse_dialog_template(bytes,used,&result));
}
