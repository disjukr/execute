#include "icon32.h"

static unsigned u16(const uint8_t *p)
{
    return (unsigned)p[0]|((unsigned)p[1]<<8);
}
static uint32_t u32(const uint8_t *p)
{
    return u16(p)|((uint32_t)u16(p+2)<<16);
}
static int disjoint(const void *a,size_t sa,const void *b,size_t sb)
{
    const uintptr_t va=(uintptr_t)a,vb=(uintptr_t)b;
    if (sa>UINTPTR_MAX-va || sb>UINTPTR_MAX-vb) return 0;
    return va+sa<=vb || vb+sb<=va;
}

int execute_shell_icon32_decode(const uint8_t *ico,size_t length,unsigned edge,
                                uint8_t *pixels,size_t color_length,
                                uint8_t *mask,size_t mask_length)
{
    if (!ico || !pixels || !mask || length<6 || (edge!=16 && edge!=32) ||
        color_length!=edge*edge*4 || mask_length!=edge*4 ||
        !disjoint(ico,length,pixels,color_length) || !disjoint(ico,length,mask,mask_length) ||
        !disjoint(pixels,color_length,mask,mask_length) || u16(ico) || u16(ico+2)!=1) return 0;
    const unsigned count=u16(ico+4);
    const size_t end=6+count*16;
    if (!count || count>64 || end>length) return 0;

    const uint8_t *dib=NULL;
    for(unsigned i=0;i<count;++i) {
        const uint8_t *entry=ico+6+i*16;
        const size_t size=u32(entry+8),offset=u32(entry+12);
        if (!size || offset<end || offset>length || size>length-offset) return 0;
        for(unsigned j=0;j<i;++j) {
            const uint8_t *previous=ico+6+j*16;
            const size_t other=u32(previous+12),other_size=u32(previous+8);
            if (offset<other+other_size && other<offset+size) return 0;
        }
        if (entry[0]!=edge || entry[1]!=edge || u16(entry+6)!=32) continue;
        if (dib || entry[2] || entry[3] || u16(entry+4)!=1 ||
            size!=40+color_length+mask_length) return 0;
        dib=ico+offset;
    }
    if (!dib || u32(dib)!=40 || u32(dib+4)!=edge || u32(dib+8)!=edge*2 ||
        u16(dib+12)!=1 || u16(dib+14)!=32 || u32(dib+16) ||
        (u32(dib+20) && u32(dib+20)!=color_length) || u32(dib+32) || u32(dib+36)) return 0;
    const uint8_t *color=dib+40,*and_rows=color+color_length;
    unsigned has_alpha=0;
    for(size_t i=3;i<color_length;i+=4) has_alpha|=color[i];
    if (!has_alpha) return 0;
    for(unsigned y=0;y<edge;++y) {
        const unsigned source=edge-1-y;
        for(unsigned x=0;x<edge;++x) {
            const uint8_t *p=color+(source*edge+x)*4;
            uint8_t *target=pixels+(y*edge+x)*4;
            for(unsigned c=0;c<3;++c) target[c]=(uint8_t)((p[c]*(unsigned)p[3]+127)/255);
            target[3]=p[3];
        }
        for(unsigned x=0;x<4;++x) mask[y*4+x]=x<edge/8?and_rows[source*4+x]:0;
    }
    return 1;
}
