#include "icon32.h"
#include "wine-document-bytes.h"

#define CHECK(cond,code) do { if (!(cond)) return (code); } while (0)
static uint8_t pixels[32*32*4],mask[32*4],copy[sizeof(wine_document_ico)];

static uint64_t digest(const uint8_t *p,size_t size)
{
    uint64_t fnv=UINT64_C(14695981039346656037);
    for(size_t i=0;i<size;++i) fnv=(fnv^p[i])*UINT64_C(1099511628211);
    return fnv;
}

static int decode(const uint8_t *data,size_t length,unsigned edge)
{
    return execute_shell_icon32_decode(data,length,edge,pixels,edge*edge*4,mask,edge*4);
}

static uint8_t authored[6+2*16+40+32*32*4+32*4];

static void pack(uint8_t *p,uint32_t value,unsigned size)
{
    for(unsigned i=0;i<size;++i) p[i]=(uint8_t)(value>>(i*8));
}

static int authored_case(unsigned edge)
{
    const size_t color_size=edge*edge*4,frame_size=40+color_size+edge*4;
    uint8_t *frame=authored+38,*color=frame+40,*and_mask=color+color_size;
    for(size_t i=0;i<sizeof(authored);++i) authored[i]=0;
    pack(authored+2,1,2);
    pack(authored+4,1,2);
    authored[6]=authored[7]=edge;
    pack(authored+10,1,2);
    pack(authored+12,32,2);
    pack(authored+14,frame_size,4);
    pack(authored+18,38,4);
    pack(frame,40,4);
    pack(frame+4,edge,4);
    pack(frame+8,edge*2,4);
    pack(frame+12,1,2);
    pack(frame+14,32,2);
    /* Bottom right must become the last destination texel, top left
     * must become the first; an invisible colored texel loses its RGB. */
    pack(color+(edge-1)*4,0xff506070,4);
    pack(color+(edge-1)*edge*4,0x80402010,4);
    pack(color+4,0x00abcdef,4);
    and_mask[(edge-1)*4]=0x80;
    if (edge==16) and_mask[(edge-1)*4+3]=0xee;
    CHECK(decode(authored,38+frame_size,edge) &&
          pixels[0]==8 && pixels[1]==16 && pixels[2]==32 && pixels[3]==128 &&
          pixels[color_size-4]==112 && pixels[color_size-3]==96 &&
          pixels[color_size-2]==80 && pixels[color_size-1]==255 &&
          !pixels[(edge-1)*edge*4+4] && !pixels[(edge-1)*edge*4+5] &&
          !pixels[(edge-1)*edge*4+6] && !pixels[(edge-1)*edge*4+7] &&
          mask[0]==0x80 && !mask[3],0);
    const uint64_t good=digest(pixels,color_size);
    pack(authored+4,2,2);
    for(unsigned i=0;i<16;++i) authored[22+i]=authored[6+i];
    CHECK(!decode(authored,38+frame_size,edge),0); /* overlapping exact duplicate */
    authored[22]=64; /* different size; otherwise valid-looking partial overlap */
    pack(authored+30,frame_size-1,4);
    pack(authored+34,39,4);
    CHECK(!decode(authored,38+frame_size,edge),0);
    pack(authored+4,1,2);
    pack(frame+8,edge,4);
    CHECK(!decode(authored,38+frame_size,edge) && digest(pixels,color_size)==good,0);
    return 1;
}

int start(void)
{
    const size_t length=sizeof(wine_document_ico);
    CHECK(decode(wine_document_ico,length,16) &&
          digest(pixels,16*16*4)==UINT64_C(0x2801dc95adda6df2) &&
          digest(mask,16*4)==UINT64_C(0x802210b673f3d19e),1);
    CHECK(pixels[52]==44 && pixels[55]==86 && (mask[1]&4) && !mask[2] && !mask[3],2);
    CHECK(decode(wine_document_ico,length,32) &&
          digest(pixels,32*32*4)==UINT64_C(0xbbdc50558b5432c2) &&
          digest(mask,32*4)==UINT64_C(0x2f1dec9833e9930d),3);
    for(size_t i=0;i<length;++i) copy[i]=wine_document_ico[i];
    /* Pinned slot 2 is the 16px DIB (offset 1846). */
    copy[1846+16]=1;
    CHECK(!decode(copy,length,16),4);
    copy[1846+16]=0;
    copy[6+12]=1;
    CHECK(!decode(copy,length,16),5);
    copy[6+12]=wine_document_ico[6+12];
    for(unsigned i=3;i<16*16*4;i+=4) copy[1846+40+i]=0;
    CHECK(!decode(copy,length,16) && !decode(wine_document_ico,length-1,16) &&
          !decode(wine_document_ico,length,8),6);
    CHECK(!execute_shell_icon32_decode(wine_document_ico,length,16,pixels,16*16*4,pixels+4,16*4) &&
          digest(pixels,32*32*4)==UINT64_C(0xbbdc50558b5432c2) &&
          digest(mask,32*4)==UINT64_C(0x2f1dec9833e9930d),7);
    CHECK(authored_case(16) && authored_case(32),8);
    return 42;
}
