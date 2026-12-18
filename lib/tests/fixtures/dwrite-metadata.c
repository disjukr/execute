/* SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <dwrite_3.h>

void start(void)
{
    HMODULE dll=LoadLibraryW(L"dwrite.dll");
    HRESULT (WINAPI *create)(DWRITE_FACTORY_TYPE,REFIID,IUnknown **)=
        (void *)GetProcAddress(dll,"DWriteCreateFactory");
    IDWriteFactory *factory;
    IDWriteFontFile *file;
    IDWriteFontFace *face;
    IDWriteFontFace2 *face2;
    DWRITE_FONT_FILE_TYPE file_type;
    DWRITE_FONT_FACE_TYPE type;
    FILETIME time={1,0};
    BOOL supported,exists;
    UINT32 count,size;
    const void *data;
    void *context;
    const WCHAR mode=GetCommandLineW()[0];
    if (!create || create(DWRITE_FACTORY_TYPE_ISOLATED,&IID_IDWriteFactory,(IUnknown **)&factory))
        ExitProcess(1);
    if (IDWriteFactory_CreateFontFileReference(factory,L"C:\\Fixture\\Metadata.ttf",&time,&file))
        ExitProcess(2);
    if (IDWriteFontFile_Analyze(file,&supported,&file_type,&type,&count) || !supported)
        ExitProcess(3);
    if (mode==L'C') {
        if (count!=4097 || type!=DWRITE_FONT_FACE_TYPE_OPENTYPE_COLLECTION) ExitProcess(9);
    } else if (count!=1 || type!=DWRITE_FONT_FACE_TYPE_TRUETYPE) ExitProcess(3);
    if (mode!=L'A') {
        if (IDWriteFactory_CreateFontFace(factory,type,1,&file,count-1,DWRITE_FONT_SIMULATIONS_NONE,&face))
            ExitProcess(4);
        if (IDWriteFontFace_QueryInterface(face,&IID_IDWriteFontFace2,(void **)&face2)) ExitProcess(5);
        if (!IDWriteFontFace2_IsMonospacedFont(face2)) ExitProcess(6);
        if (!IDWriteFontFace2_IsSymbolFont(face2)) ExitProcess(7);
        if (!!IDWriteFontFace2_IsColorFont(face2)!=(mode!=L'T')) ExitProcess(8);
        if (mode==L'O') {
            IDWriteFontFace4 *face4;
            if (IDWriteFontFace_QueryInterface(face,&IID_IDWriteFontFace4,(void **)&face4)) ExitProcess(14);
            if (!(IDWriteFontFace4_GetGlyphImageFormats(face4)&DWRITE_GLYPH_IMAGE_FORMATS_TRUETYPE))
                ExitProcess(15);
            IDWriteFontFace4_Release(face4);
        }
        if (mode==L'F') {
            const UINT32 tags[]={DWRITE_MAKE_OPENTYPE_TAG('p','o','s','t'),DWRITE_MAKE_OPENTYPE_TAG('c','m','a','p'),
                DWRITE_MAKE_OPENTYPE_TAG('C','O','L','R'),DWRITE_MAKE_OPENTYPE_TAG('C','P','A','L')};
            for (UINT i=0;i<ARRAYSIZE(tags);i++) {
                if (IDWriteFontFace_TryGetFontTable(face,tags[i],&data,&size,&context,&exists) ||
                    !exists || !data || size!=131072 || ((const BYTE *)data)[size-1]!=0xa0+i)
                    ExitProcess(10+i);
                IDWriteFontFace_ReleaseFontTable(face,context);
            }
        }
        IDWriteFontFace2_Release(face2);
        IDWriteFontFace_Release(face);
    }
    IDWriteFontFile_Release(file);
    IDWriteFactory_Release(factory);
    ExitProcess(42);
}
