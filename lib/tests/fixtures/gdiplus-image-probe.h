/* GDI+ 1.1, memory-backed bitmaps. Exercise the same flat exports that
 * the C++ image wrappers import, including on a non-default-DPI surface. */
static void check_gdiplus_images(HMODULE graphics)
{
#define GDIP_PROC(name) __typeof__(&name) p##name = (void *)required(graphics,#name)
    GDIP_PROC(GdipCreateBitmapFromScan0);
    GDIP_PROC(GdipBitmapSetResolution);
    GDIP_PROC(GdipGetImageGraphicsContext);
    GDIP_PROC(GdipCreateBitmapFromGraphics);
    GDIP_PROC(GdipGetImagePixelFormat);
    GDIP_PROC(GdipGetImageHorizontalResolution);
    GDIP_PROC(GdipCloneBitmapAreaI);
    GDIP_PROC(GdipBitmapGetPixel);
    GDIP_PROC(GdipImageGetFrameDimensionsCount);
    GDIP_PROC(GdipImageGetFrameDimensionsList);
    GDIP_PROC(GdipImageGetFrameCount);
    GDIP_PROC(GdipImageSelectActiveFrame);
    GDIP_PROC(GdipSetPropertyItem);
    GDIP_PROC(GdipGetPropertyItem);
    GDIP_PROC(GdipGetPropertyItemSize);
    GDIP_PROC(GdipGetPropertyCount);
    GDIP_PROC(GdipRemovePropertyItem);
    GDIP_PROC(GdipSetInterpolationMode);
    GDIP_PROC(GdipSetPixelOffsetMode);
    GDIP_PROC(GdipDrawImageI);
    GDIP_PROC(GdipDrawImageRectRect);
    GDIP_PROC(GdipRotateWorldTransform);
    GDIP_PROC(GdipResetWorldTransform);
    GDIP_PROC(GdipDeleteGraphics);
    GDIP_PROC(GdipDisposeImage);
#undef GDIP_PROC
    ARGB source[]={0xffff0000,0xff00ff00,0xff0000ff,0xffeeccaa,
                   0xffaa0000,0xff00aa00,0xff0000aa,0xff555555};
    ARGB dest[60]={0},color=0;
    GpBitmap *src,*target,*copy;
    GpGraphics *g;
    PixelFormat format;
    REAL dpi;
    if (pGdipCreateBitmapFromScan0(4,2,16,PixelFormat32bppARGB,(BYTE *)source,&src) ||
        pGdipCreateBitmapFromScan0(10,6,40,PixelFormat32bppARGB,(BYTE *)dest,&target) ||
        pGdipBitmapSetResolution(src,96,96) || pGdipBitmapSetResolution(target,144,144) ||
        pGdipGetImageGraphicsContext((GpImage *)target,&g) ||
        pGdipCreateBitmapFromGraphics(4,2,g,&copy) ||
        pGdipGetImagePixelFormat((GpImage *)copy,&format) || format!=PixelFormat32bppPARGB ||
        pGdipGetImageHorizontalResolution((GpImage *)copy,&dpi) || dpi!=144 ||
        pGdipDisposeImage((GpImage *)copy)) ExitProcess(2901);
    if (pGdipCloneBitmapAreaI(1,0,2,2,PixelFormatDontCare,src,&copy) ||
        pGdipGetImageHorizontalResolution((GpImage *)copy,&dpi) || dpi!=96 ||
        pGdipBitmapGetPixel(copy,0,0,&color) || color!=source[1] ||
        pGdipBitmapGetPixel(copy,1,1,&color) || color!=source[6] ||
        pGdipDisposeImage((GpImage *)copy) ||
        pGdipCloneBitmapAreaI(3,0,0x7fffffff,1,PixelFormatDontCare,src,&copy)!=InvalidParameter)
        ExitProcess(2902);
    UINT count=0;
    GUID page={0},other={0};
    GpImage *image=(GpImage *)src;
    if (pGdipImageGetFrameDimensionsCount(image,&count) || count!=1 ||
        pGdipImageGetFrameDimensionsList(image,&page,1) || page.Data1!=0x7462dc86 ||
        pGdipImageGetFrameDimensionsList(image,&page,0)!=InvalidParameter ||
        pGdipImageGetFrameCount(image,NULL,&count) || count!=1 ||
        pGdipImageGetFrameCount(image,&other,&count) || count!=1 ||
        pGdipImageSelectActiveFrame(image,&page,0) || pGdipImageSelectActiveFrame(image,&page,1) ||
        pGdipImageSelectActiveFrame(image,NULL,0)!=InvalidParameter)
        ExitProcess(2903);

    WORD orientation=6;
    char label[]="test";
    PropertyItem item={0x112,sizeof(WORD),3,&orientation},text={0x10e,sizeof(label),2,label};
    struct { PropertyItem item; BYTE value[16]; } result;
    UINT bytes=0;
    if (pGdipSetPropertyItem(image,&item) || pGdipSetPropertyItem(image,&text)) ExitProcess(2904);
    orientation=3;
    label[0]='X';
    if (pGdipSetPropertyItem(image,&item) || pGdipGetPropertyCount(image,&count) || count!=2 ||
        pGdipGetPropertyItemSize(image,item.id,&bytes) || bytes!=sizeof(item)+sizeof(WORD) ||
        pGdipGetPropertyItem(image,item.id,bytes,&result.item) ||
        result.item.value!=result.value || *(WORD *)result.value!=3 ||
        pGdipRemovePropertyItem(image,item.id) || pGdipRemovePropertyItem(image,item.id)!=GenericError ||
        pGdipGetPropertyItemSize(image,text.id,&bytes) || bytes!=sizeof(item)+sizeof(label) ||
        pGdipGetPropertyItem(image,text.id,bytes,&result.item) || result.value[0]!='t' ||
        pGdipRemovePropertyItem(image,text.id) || pGdipGetPropertyCount(image,&count) || count)
        ExitProcess(2905);
    /* Native GDI+ renders this 96-DPI image at 6 by 3 on the 144-DPI
     * target. PixelOffsetModeHalf samples the centre of each pixel. */
    if (pGdipSetInterpolationMode(g,InterpolationModeNearestNeighbor) ||
        pGdipSetPixelOffsetMode(g,PixelOffsetModeHalf) || pGdipDrawImageI(g,image,1,1))
        ExitProcess(2907);
    const UINT columns[]={0,1,1,2,3,3};
    for (UINT i=0;i<6;i++)
        if (dest[11+i]!=source[columns[i]] || dest[31+i]!=source[4+columns[i]])
            ExitProcess(2908);
    if (dest[10] || dest[17] || dest[41] ||
        pGdipDrawImageRectRect(g,image,1.5f,4,4,2,0.5f,0,3,2,UnitPixel,NULL,NULL,NULL) ||
        dest[40] || dest[41]!=source[0] || dest[42]!=source[1] ||
        dest[43]!=source[2] || dest[44]!=source[2] || dest[45]) ExitProcess(2909);
    if (pGdipRotateWorldTransform(g,90,MatrixOrderAppend) || pGdipResetWorldTransform(g) ||
        pGdipDeleteGraphics(g) || pGdipDisposeImage(image) ||
        pGdipDisposeImage((GpImage *)target)) ExitProcess(2906);
}
