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
    return 42;
}
