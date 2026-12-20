#define COBJMACROS
#include <windows.h>
#include <ole2.h>

// 2x1 RGBA pixels 0xfff01044 and 0x8000ff00 with gAMA and cHRM chunks.
static const BYTE png[]={
    137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,
    0,0,0,2,0,0,0,1,8,6,0,0,0,244,34,127,
    138,
    0,0,0,4,103,65,77,65,0,0,177,143,11,252,97,5,
    0,0,0,32,99,72,82,77,0,0,122,38,0,0,128,132,
    0,0,250,0,0,0,128,232,0,0,117,48,0,0,234,96,
    0,0,58,152,0,0,23,112,156,186,81,60,
    0,0,0,17,73,68,65,84,120,156,99,248,32,224,242,
    159,225,63,67,3,0,18,9,3,195,163,92,218,34,0,0,
    0,0,73,69,78,68,174,66,96,130
};

#define LOAD(name,...) int (WINAPI *name)(__VA_ARGS__)=(void *)GetProcAddress(g,#name); if (!name) ExitProcess(172)

static void check_properties(HMODULE g,void *bitmap)
{
    struct property { DWORD id,length; WORD type; void *value; };
    LOAD(GdipGetPropertyCount,void *,UINT *);
    LOAD(GdipGetPropertyIdList,void *,UINT,DWORD *);
    LOAD(GdipGetPropertySize,void *,UINT *,UINT *);
    LOAD(GdipGetPropertyItemSize,void *,DWORD,UINT *);
    LOAD(GdipGetPropertyItem,void *,DWORD,UINT,struct property *);
    LOAD(GdipGetAllPropertyItems,void *,UINT,UINT,struct property *);
    struct { struct property item; ULONG data[2]; } gamma;
    struct { struct property items[3]; ULONG data[18]; } all;
    UINT size=0x1234,count;
    DWORD ids[3];
    /* No EXIF orientation. A missing tag must leave the size untouched. */
    if (GdipGetPropertyItemSize(NULL,0x112,&size)!=2 ||
        GdipGetPropertyItemSize(bitmap,0x112,&size)!=19 || size!=0x1234 ||
        GdipGetPropertyItem(bitmap,0x112,sizeof(gamma),&gamma.item)!=19) ExitProcess(180);
    if (GdipGetPropertyItemSize(bitmap,0x301,&size) || size!=sizeof(gamma) ||
        GdipGetPropertyItem(bitmap,0x301,size-1,&gamma.item)!=2 ||
        GdipGetPropertyItem(bitmap,0x301,size,&gamma.item) || gamma.item.value!=gamma.data ||
        gamma.item.id!=0x301 || gamma.item.length!=8 || gamma.item.type!=5 ||
        gamma.data[0]!=100000 || gamma.data[1]!=45455) ExitProcess(181);
    if (GdipGetPropertyCount(bitmap,&count) || count!=3 ||
        GdipGetPropertyIdList(bitmap,2,ids)!=2 || GdipGetPropertyIdList(bitmap,3,ids) ||
        ids[0]!=0x301 || ids[1]!=0x13e || ids[2]!=0x13f ||
        GdipGetPropertySize(bitmap,&size,&count) || count!=3 || size!=sizeof(all) ||
        GdipGetAllPropertyItems(bitmap,size,count,all.items) || all.items[0].value!=all.data ||
        all.items[1].value!=all.data+2 || all.items[2].value!=all.data+6 ||
        all.data[2]!=31270 || all.data[3]!=100000 || all.data[16]!=6000 ||
        all.data[17]!=100000) ExitProcess(182);
}

static void check_matrices(HMODULE g)
{
    LOAD(GdipCreateMatrix2,float,float,float,float,float,float,void **);
    LOAD(GdipRotateMatrix,void *,float,int);
    LOAD(GdipIsMatrixInvertible,void *,BOOL *);
    LOAD(GdipInvertMatrix,void *);
    LOAD(GdipTransformMatrixPointsI,void *,POINT *,int);
    LOAD(GdipDeleteMatrix,void *);
    void *matrix;
    BOOL invertible;
    POINT p={2,1};
    if (GdipCreateMatrix2(1,0,0,1,7,2,&matrix) || GdipRotateMatrix(matrix,90,2)!=2 ||
        GdipRotateMatrix(matrix,90,0) || GdipTransformMatrixPointsI(matrix,NULL,1)!=2 ||
        GdipTransformMatrixPointsI(matrix,&p,INT_MAX)!=2 ||
        GdipTransformMatrixPointsI(matrix,&p,1) || p.x!=6 || p.y!=4 ||
        GdipIsMatrixInvertible(matrix,&invertible) || !invertible || GdipInvertMatrix(matrix) ||
        GdipTransformMatrixPointsI(matrix,&p,1) || p.x!=2 || p.y!=1 ||
        GdipDeleteMatrix(matrix)) ExitProcess(183);
    if (GdipCreateMatrix2(1,1,2,2,0,0,&matrix) || GdipIsMatrixInvertible(matrix,&invertible) ||
        invertible || GdipInvertMatrix(matrix)!=2 || GdipDeleteMatrix(matrix)) ExitProcess(184);
}

static void check_image_transform(HMODULE g,void *src)
{
    LOAD(GdipCreateMatrix2,float,float,float,float,float,float,void **);
    LOAD(GdipSetMatrixElements,void *,float,float,float,float,float,float);
    LOAD(GdipSetWorldTransform,void *,void *);
    LOAD(GdipResetWorldTransform,void *);
    LOAD(GdipSetInterpolationMode,void *,int);
    LOAD(GdipCreateBitmapFromScan0,int,int,int,int,void *,void **);
    LOAD(GdipGetImageGraphicsContext,void *,void **);
    LOAD(GdipDrawImageRectI,void *,void *,int,int,int,int);
    LOAD(GdipBitmapGetPixel,void *,int,int,DWORD *);
    LOAD(GdipDeleteGraphics,void *);
    LOAD(GdipDeleteMatrix,void *);
    LOAD(GdipDisposeImage,void *);
    void *matrix,*dst,*dc;
    DWORD color;
    /* A clockwise turn around the translated origin must preserve both
     * alpha values and leave the adjacent transparent column alone. */
    if (GdipCreateBitmapFromScan0(4,4,0,0x26200a,NULL,&dst) ||
        GdipGetImageGraphicsContext(dst,&dc) || GdipCreateMatrix2(0,1,-1,0,2,1,&matrix) ||
        GdipSetWorldTransform(dc,matrix) || GdipDrawImageRectI(dc,src,0,0,2,1) ||
        GdipBitmapGetPixel(dst,1,1,&color) || color!=0xfff01044 ||
        GdipBitmapGetPixel(dst,1,2,&color) || color!=0x8000ff00 ||
        GdipBitmapGetPixel(dst,0,1,&color) || color) ExitProcess(185);
    /* Scale across the left clip edge and mirror on a separate row. */
    if (GdipSetInterpolationMode(dc,5) || GdipSetMatrixElements(matrix,2,0,0,1,-1,3) ||
        GdipSetWorldTransform(dc,matrix) || GdipDrawImageRectI(dc,src,0,0,2,1) ||
        GdipBitmapGetPixel(dst,0,3,&color) || color!=0xfff01044 ||
        GdipBitmapGetPixel(dst,2,3,&color) || color!=0x8000ff00 ||
        GdipBitmapGetPixel(dst,3,3,&color) || color ||
        GdipResetWorldTransform(dc) || GdipDrawImageRectI(dc,src,4,0,-2,1) ||
        GdipBitmapGetPixel(dst,2,0,&color) || color!=0x8000ff00 ||
        GdipBitmapGetPixel(dst,3,0,&color) || color!=0xfff01044) ExitProcess(186);
    if (GdipSetMatrixElements(matrix,1000000,0,0,1000000,0,0) ||
        GdipSetWorldTransform(dc,matrix) || GdipDrawImageRectI(dc,src,0,0,2,1) ||
        GdipBitmapGetPixel(dst,3,3,&color) || color!=0xfff01044 ||
        GdipDeleteGraphics(dc) || GdipDeleteMatrix(matrix) || GdipDisposeImage(dst)) ExitProcess(187);
}

static void check_paths(HMODULE g)
{
    LOAD(GdipCreateBitmapFromScan0,int,int,int,int,void *,void **);
    LOAD(GdipGetImageGraphicsContext,void *,void **);
    LOAD(GdipCreatePen1,DWORD,float,int,void **);
    LOAD(GdipCreateSolidFill,DWORD,void **);
    LOAD(GdipCreatePath,int,void **);
    LOAD(GdipAddPathPolygonI,void *,const POINT *,int);
    LOAD(GdipAddPathRectangleI,void *,int,int,int,int);
    LOAD(GdipAddPathBezierI,void *,int,int,int,int,int,int,int,int);
    LOAD(GdipFlattenPath,void *,void *,float);
    LOAD(GdipSetPenLineCap197819,void *,int,int,int);
    LOAD(GdipGetPenStartCap,void *,int *);
    LOAD(GdipSetPenWidth,void *,float);
    LOAD(GdipSetPenDashArray,void *,const float *,int);
    LOAD(GdipFillRectangleI,void *,void *,int,int,int,int);
    LOAD(GdipTranslateWorldTransform,void *,float,float,int);
    LOAD(GdipResetWorldTransform,void *);
    LOAD(GdipGetPointCount,void *,int *);
    LOAD(GdipResetPath,void *);
    LOAD(GdipDrawLineI,void *,void *,int,int,int,int);
    LOAD(GdipFillPath,void *,void *,void *);
    LOAD(GdipBitmapGetPixel,void *,int,int,DWORD *);
    LOAD(GdipDeletePath,void *);
    LOAD(GdipDeleteBrush,void *);
    LOAD(GdipDeletePen,void *);
    LOAD(GdipDeleteGraphics,void *);
    LOAD(GdipDisposeImage,void *);
#undef LOAD
    void *bitmap,*graphics,*brush,*pen,*path;
    const POINT points[]={{2,2},{12,2},{12,12},{2,12}};
    DWORD color;
    int count;
    if (GdipCreateBitmapFromScan0(16,32,0,0x26200a,NULL,&bitmap) ||
        GdipGetImageGraphicsContext(bitmap,&graphics) ||
        GdipCreatePen1(0xff102030,1,2,&pen) || GdipCreateSolidFill(0xff665544,&brush) ||
        GdipCreatePath(0,&path) || GdipAddPathPolygonI(path,points,4) ||
        GdipAddPathRectangleI(path,4,4,4,4) || GdipGetPointCount(path,&count) || count!=8 ||
        GdipFillPath(graphics,brush,path) || GdipBitmapGetPixel(bitmap,3,3,&color) ||
        color!=0xff665544 || GdipBitmapGetPixel(bitmap,5,5,&color) || color ||
        GdipResetPath(path) || GdipGetPointCount(path,&count) || count) ExitProcess(173);
    if (GdipDrawLineI(graphics,pen,1,16,12,16) ||
        GdipBitmapGetPixel(bitmap,6,16,&color) || color!=0xff102030 ||
        GdipBitmapGetPixel(bitmap,6,15,&color) || color) ExitProcess(174);
    if (GdipTranslateWorldTransform(graphics,5,5,0) || GdipFillRectangleI(graphics,brush,0,0,2,2) ||
        GdipResetWorldTransform(graphics) || GdipBitmapGetPixel(bitmap,5,5,&color) || color!=0xff665544 ||
        GdipBitmapGetPixel(bitmap,0,0,&color) || color) ExitProcess(175);
    if (GdipSetPenWidth(pen,4) || GdipSetPenLineCap197819(pen,1,0,0) ||
        GdipGetPenStartCap(pen,&count) || count!=1 || GdipDrawLineI(graphics,pen,5,21,10,21) ||
        GdipBitmapGetPixel(bitmap,4,21,&color) || color!=0xff102030 ||
        GdipBitmapGetPixel(bitmap,11,21,&color) || color) ExitProcess(176);
    const float dashes[]={3,2};
    if (GdipSetPenWidth(pen,1) || GdipSetPenLineCap197819(pen,0,0,0) ||
        GdipSetPenDashArray(pen,dashes,2) || GdipDrawLineI(graphics,pen,1,26,15,26) ||
        GdipBitmapGetPixel(bitmap,2,26,&color) || color!=0xff102030 ||
        GdipBitmapGetPixel(bitmap,5,26,&color) || color ||
        GdipBitmapGetPixel(bitmap,7,26,&color) || color!=0xff102030) ExitProcess(177);
    if (GdipAddPathBezierI(path,0,0,0,30,15,30,15,0) || GdipFlattenPath(path,NULL,0.25f) ||
        GdipGetPointCount(path,&count) || count<5 ||
        GdipDeletePath(path) || GdipDeleteBrush(brush) || GdipDeletePen(pen) ||
        GdipDeleteGraphics(graphics) || GdipDisposeImage(bitmap)) ExitProcess(178);
    /* Long, narrow images must survive both the temporary bitmap DC and
     * a single filled path spanning the whole row. */
    enum { width=32771 };
    if (GdipCreateBitmapFromScan0(width,2,0,0x26200a,NULL,&bitmap) ||
        GdipGetImageGraphicsContext(bitmap,&graphics) ||
        GdipCreateSolidFill(0xffab1234,&brush) || GdipCreatePath(0,&path) ||
        GdipAddPathRectangleI(path,0,0,width,1) || GdipFillPath(graphics,brush,path) ||
        GdipBitmapGetPixel(bitmap,width-1,0,&color) || color!=0xffab1234 ||
        GdipBitmapGetPixel(bitmap,width-1,1,&color) || color ||
        GdipDeletePath(path) || GdipDeleteBrush(brush) ||
        GdipDeleteGraphics(graphics) || GdipDisposeImage(bitmap)) ExitProcess(179);
}

void start(void)
{
    HMODULE g=LoadLibraryW(L"gdiplus.dll"),o=LoadLibraryW(L"ole32.dll");
    HRESULT (WINAPI *create)(HGLOBAL,BOOL,IStream **)=(void *)GetProcAddress(o,"CreateStreamOnHGlobal");
    int (WINAPI *load)(IStream *,void **)=(void *)GetProcAddress(g,"GdipCreateBitmapFromStreamICM");
    int (WINAPI *file)(LPCWSTR,void **)=(void *)GetProcAddress(g,"GdipLoadImageFromFile");
    int (WINAPI *pixel)(void *,INT,INT,DWORD *)=(void *)GetProcAddress(g,"GdipBitmapGetPixel");
    int (WINAPI *dispose)(void *)=(void *)GetProcAddress(g,"GdipDisposeImage");
    int (WINAPI *size)(void *,float *,float *)=(void *)GetProcAddress(g,"GdipGetImageDimension");
    int (WINAPI *rotate)(void *,int)=(void *)GetProcAddress(g,"GdipImageRotateFlip");
    int (WINAPI *format)(void *,GUID *)=(void *)GetProcAddress(g,"GdipGetImageRawFormat");
    int (WINAPI *iconFrom)(void *,HICON *)=(void *)GetProcAddress(g,"GdipCreateHICONFromBitmap");
    int (WINAPI *iconTo)(HICON,void **)=(void *)GetProcAddress(g,"GdipCreateBitmapFromHICON");
    BOOL (WINAPI *destroyIcon)(HICON)=(void *)GetProcAddress(LoadLibraryW(L"user32.dll"),"DestroyIcon");
    if (!create || !load || !file || !pixel || !dispose || !size || !format ||
        !iconFrom || !iconTo || !destroyIcon) ExitProcess(151);
    check_paths(g);
    check_matrices(g);
    HICON icon;
    void *copy;

    IStream *stream;
    void *bitmap;
    ULONG n;
    if (create(NULL,TRUE,&stream) || IStream_Write(stream,png,sizeof(png),&n) || n!=sizeof(png)) ExitProcess(152);
    if (load(stream,&bitmap) || !bitmap) ExitProcess(153);
    IStream_Release(stream);
    check_properties(g,bitmap);
    check_image_transform(g,bitmap);
    float width,height;
    GUID codec;
    DWORD color;
    if (size(bitmap,&width,&height) || width!=2 || height!=1 || format(bitmap,&codec) ||
        codec.Data1!=0xb96b3caf) ExitProcess(154);
    int (WINAPI *resolution)(void *,float,float)=(void *)GetProcAddress(g,"GdipBitmapSetResolution");
    int (WINAPI *context)(void *,void **)=(void *)GetProcAddress(g,"GdipGetImageGraphicsContext");
    int (WINAPI *dpiX)(void *,float *)=(void *)GetProcAddress(g,"GdipGetDpiX");
    int (WINAPI *dpiY)(void *,float *)=(void *)GetProcAddress(g,"GdipGetDpiY");
    int (WINAPI *deleteGraphics)(void *)=(void *)GetProcAddress(g,"GdipDeleteGraphics");
    void *graphics;
    float xdpi,ydpi;
    if (!resolution || !context || !dpiX || !dpiY || !deleteGraphics ||
        resolution(bitmap,120,144) || context(bitmap,&graphics) ||
        dpiX(NULL,&xdpi)!=2 || dpiY(graphics,NULL)!=2 ||
        dpiX(graphics,&xdpi) || dpiY(graphics,&ydpi) || xdpi!=120 || ydpi!=144 ||
        deleteGraphics(graphics)) ExitProcess(170);
    if (iconFrom(bitmap,&icon) || !icon || iconTo(icon,&copy) || !copy || !destroyIcon(icon)) ExitProcess(166);
    if (pixel(copy,0,0,&color) || color!=0xfff01044) ExitProcess(167);
    int (WINAPI *attributes)(void **)=(void *)GetProcAddress(g,"GdipCreateImageAttributes");
    int (WINAPI *release)(void *)=(void *)GetProcAddress(g,"GdipDisposeImageAttributes");
    int (WINAPI *matrix)(void *,int,BOOL,const void *,const void *,int)=
        (void *)GetProcAddress(g,"GdipSetImageAttributesColorMatrix");
    int (WINAPI *draw)(void *,void *,int,int,int,int,int,int,int,int,int,void *,void *,void *)=
        (void *)GetProcAddress(g,"GdipDrawImageRectRectI");
    // Swap red and blue using the default adjustment, then disable the
    // transform. Drawing into a second bitmap must not recolor the source.
    static const float swap[5][5]={{0,0,1},{0,1},{1},{0,0,0,1},{0,0,0,0,1}};
    void *attr;
    if (!attributes || !release || !matrix || !draw || attributes(&attr) ||
        matrix(attr,0,TRUE,swap,NULL,2)!=2 || matrix(attr,0,TRUE,swap,NULL,0) ||
        context(copy,&graphics) || draw(graphics,bitmap,0,0,1,1,0,0,1,1,2,attr,NULL,NULL) ||
        pixel(copy,0,0,&color) || color!=0xff4410f0 ||
        matrix(attr,0,FALSE,NULL,NULL,0) ||
        draw(graphics,bitmap,0,0,1,1,0,0,1,1,2,attr,NULL,NULL) ||
        pixel(copy,0,0,&color) || color!=0xfff01044 || deleteGraphics(graphics) ||
        release(attr)) ExitProcess(171);
    if (pixel(copy,1,0,&color) || color!=0x8000ff00 || dispose(copy)) ExitProcess(168);
    if (pixel(bitmap,0,0,&color) || color!=0xfff01044 ||
        pixel(bitmap,1,0,&color) || color!=0x8000ff00 || dispose(bitmap)) ExitProcess(155);

    if (create(NULL,TRUE,&stream) || IStream_Write(stream,png,51,&n) || n!=51) ExitProcess(156);
    bitmap=(void *)1;
    if (!load(stream,&bitmap) || bitmap) ExitProcess(157);
    IStream_Release(stream);

    static const WCHAR path[]=L"C:\\Apps\\test.png";
    HANDLE h=CreateFileW(path,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    if (h==INVALID_HANDLE_VALUE || !WriteFile(h,png,sizeof(png),&n,NULL) ||
        n!=sizeof(png) || !CloseHandle(h)) ExitProcess(158);
    if (file(path,&bitmap) || !bitmap || pixel(bitmap,1,0,&color) ||
        color!=0x8000ff00) ExitProcess(159);
    // Rotate clockwise, then mirror vertically. The caller keeps the same
    // image pointer, including the translucent green pixel in the new row.
    if (!rotate || rotate(NULL,1)!=2 || rotate(bitmap,1) ||
        size(bitmap,&width,&height) || width!=1 || height!=2 ||
        pixel(bitmap,0,0,&color) || color!=0xfff01044 ||
        pixel(bitmap,0,1,&color) || color!=0x8000ff00 ||
        rotate(bitmap,6) || pixel(bitmap,0,0,&color) || color!=0x8000ff00 ||
        pixel(bitmap,0,1,&color) || color!=0xfff01044 || dispose(bitmap)) ExitProcess(169);

    // A positive-height packed DIB starts at the bottom. Conversion to an
    // HBITMAP and back must preserve orientation and own the returned copy.
    int (WINAPI *dib)(const BITMAPINFO *,void *,void **)=(void *)GetProcAddress(g,"GdipCreateBitmapFromGdiDib");
    int (WINAPI *from)(HBITMAP,HPALETTE,void **)=(void *)GetProcAddress(g,"GdipCreateBitmapFromHBITMAP");
    int (WINAPI *to)(void *,HBITMAP *,DWORD)=(void *)GetProcAddress(g,"GdipCreateHBITMAPFromBitmap");
    BOOL (WINAPI *destroy)(HGDIOBJ)=(void *)GetProcAddress(LoadLibraryW(L"gdi32.dll"),"DeleteObject");
    BITMAPINFO info={.bmiHeader={sizeof(BITMAPINFOHEADER),1,2,1,24,BI_RGB}};
    BYTE rgb[]={3,2,1,0,0x66,0x55,0x44,0};
    HBITMAP native=NULL;
    if (!dib || !from || !to || !destroy || from(NULL,NULL,&bitmap)!=2) ExitProcess(160);
    if (dib(&info,rgb,&bitmap) || pixel(bitmap,0,0,&color) || color!=0xff445566 ||
        pixel(bitmap,0,1,&color) || color!=0xff010203) ExitProcess(161);
    if (iconFrom(bitmap,&icon) || !icon || iconTo(icon,&copy) || !copy ||
        !destroyIcon(icon) || pixel(copy,0,0,&color) || color!=0xff445566 ||
        pixel(copy,0,1,&color) || color!=0xff010203 || dispose(copy)) ExitProcess(169);
    if (to(bitmap,&native,0) || !native || dispose(bitmap)) ExitProcess(162);
    if (from(native,NULL,&bitmap) || !bitmap || !destroy(native)) ExitProcess(163);
    if (pixel(bitmap,0,0,&color) || color!=0xff445566 || pixel(bitmap,0,1,&color) ||
        color!=0xff010203 || dispose(bitmap)) ExitProcess(164);
    info.bmiHeader.biHeight=INT_MIN;
    if (dib(&info,rgb,&bitmap)!=2) ExitProcess(165);
    ExitProcess(42);
}
