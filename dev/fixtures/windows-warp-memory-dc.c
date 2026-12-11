/* SPDX-License-Identifier: MIT */
#include <windows.h>

struct memory_dc {
    void *memory;
    UINT format,width,height,pitch;
    HDC device_dc;
    const PALETTEENTRY *colors;
    HDC dc;
    HBITMAP bitmap;
};
struct destroy_dc { HDC dc; HBITMAP bitmap; };

typedef LONG (WINAPI *create_memory_dc)(struct memory_dc *);
typedef LONG (WINAPI *destroy_memory_dc)(const struct destroy_dc *);

#define BIND_GDI(name) __typeof__(&name) p##name = (void *)GetProcAddress(gdi, #name)

void start(void)
{
    HMODULE gdi=LoadLibraryW(L"gdi32.dll");
    if (!gdi) ExitProcess(50);
    BIND_GDI(CreateCompatibleDC);
    BIND_GDI(DeleteDC);
    BIND_GDI(GetObjectW);
    BIND_GDI(GetCurrentObject);
    BIND_GDI(GetPixel);
    BIND_GDI(SetPixel);
    BIND_GDI(GetDIBits);
    create_memory_dc create=(void *)GetProcAddress(gdi,"D3DKMTCreateDCFromMemory");
    destroy_memory_dc destroy_memory=(void *)GetProcAddress(gdi,"D3DKMTDestroyDCFromMemory");
    if (!pCreateCompatibleDC || !pDeleteDC || !pGetObjectW || !pGetCurrentObject ||
        !pGetPixel || !pSetPixel || !pGetDIBits || !create || !destroy_memory) ExitProcess(50);

    const LONG invalid=(LONG)0xc000000d, unsupported=(LONG)0xc00000bb;
    DWORD backing[8]={0x00112233,0x00445566,0xabcdef01,0xabcdef02,0x00778899,0x00aabbcc,0xabcdef03,0xabcdef04};
    HDC parent=pCreateCompatibleDC(NULL);
    if (!parent) ExitProcess(51);

    struct memory_dc info={backing,21,2,2,16,parent,NULL,NULL,NULL};
    struct memory_dc bad=info;
    bad.pitch=4;
    SetLastError(1295);
    if (create(NULL)!=invalid || create(&bad)!=invalid ||
        bad.dc || bad.bitmap || GetLastError()!=1295) ExitProcess(52);
    bad=info;
    bad.memory=(void*)4;
    if (create(&bad)!=invalid) ExitProcess(53);
    bad=info;
    bad.format=23;
    if (create(&bad)!=unsupported || GetLastError()!=1295) ExitProcess(54);

    if (create(&info) || !info.dc || !info.bitmap || GetLastError()!=1295) ExitProcess(55);
    BITMAP bitmap;
    if (pGetObjectW(info.bitmap,sizeof(bitmap),&bitmap)!=sizeof(bitmap) ||
        bitmap.bmBits!=backing || bitmap.bmWidth!=2 || bitmap.bmHeight!=2 ||
        bitmap.bmWidthBytes!=16 || bitmap.bmBitsPixel!=32) ExitProcess(56);
    if (pGetCurrentObject(info.dc,OBJ_BITMAP)!=info.bitmap || pGetPixel(info.dc,0,0)!=RGB(0x11,0x22,0x33) ||
        pGetPixel(info.dc,1,1)!=RGB(0xaa,0xbb,0xcc)) ExitProcess(57);
    backing[0]=0x00010203;
    if (pGetPixel(info.dc,0,0)!=RGB(1,2,3)) ExitProcess(58);
    if (pSetPixel(info.dc,1,1,RGB(4,5,6))!=RGB(4,5,6) || (backing[5]&0xffffffu)!=0x040506u ||
        backing[2]!=0xabcdef01 || backing[3]!=0xabcdef02 ||
        backing[6]!=0xabcdef03 || backing[7]!=0xabcdef04) ExitProcess(59);

    BITMAPINFO output_info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=2,.biHeight=-2,
                                        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    DWORD output[4]={0};
    if (pGetDIBits(parent,info.bitmap,0,2,output,&output_info,DIB_RGB_COLORS)!=2 ||
        output[0]!=backing[0] || output[1]!=backing[1] || output[2]!=backing[4] || output[3]!=backing[5])
        ExitProcess(65);

    struct destroy_dc destroy={parent,info.bitmap};
    if (destroy_memory(NULL)!=invalid || destroy_memory(&destroy)!=invalid)
        ExitProcess(60);
    destroy.dc=info.dc;
    SetLastError(1485);
    if (destroy_memory(&destroy) || destroy_memory(&destroy)!=invalid ||
        GetLastError()!=1485) ExitProcess(61);
    if (pGetObjectW(info.bitmap,sizeof(bitmap),&bitmap) || (backing[5]&0xffffffu)!=0x040506u)
        ExitProcess(62);

    info.format=22;
    if (create(&info)) ExitProcess(63);
    destroy=(struct destroy_dc){info.dc,info.bitmap};
    if (destroy_memory(&destroy) || !pDeleteDC(parent)) ExitProcess(64);
    FreeLibrary(gdi);
    ExitProcess(42);
}
