/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#include "windows-graphics-probe.h"
#include <wincodec.h>

/* A 2×1 RGBA PNG with opaque and translucent pixels. */
static const BYTE image[] = {
    137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82,
    0, 0, 0, 2, 0, 0, 0, 1, 8, 6, 0, 0, 0, 244, 34, 127, 138,
    0, 0, 0, 17, 73, 68, 65, 84, 120, 156, 99, 120, 38, 224, 246, 159,
    107, 218, 165, 4, 0, 18, 54, 4, 14, 240, 142, 17, 185, 0, 0, 0,
    0, 73, 69, 78, 68, 174, 66, 96, 130,
};

typedef HRESULT (WINAPI *imaging_factory_fn)(UINT, IWICImagingFactory **);
typedef IStream *(WINAPI *memory_stream_fn)(const BYTE *, UINT);

static void require_success(HRESULT result, DWORD phase)
{
    if (FAILED(result)) ExitProcess((phase << 24) | ((DWORD)result & 0xffffff));
}

void start(void)
{
    HMODULE codec = load_system_library(L"WindowsCodecs.dll");
    if (!codec) ExitProcess(0x01000000 | GetLastError());
    imaging_factory_fn get_factory = (void *)GetProcAddress(codec, "WICCreateImagingFactory_Proxy");
    HMODULE shell = LoadLibraryW(L"shcore.dll");
    memory_stream_fn memory_stream = (void *)GetProcAddress(shell, "SHCreateMemStream");
    if (!get_factory || !memory_stream) ExitProcess(2);

    IWICImagingFactory *factory = NULL;
    require_success(get_factory(WINCODEC_SDK_VERSION, &factory), 3);
    IStream *input = memory_stream(image, sizeof(image));
    if (!input) ExitProcess(5);
    IWICBitmapDecoder *decoder = NULL;
    require_success(IWICImagingFactory_CreateDecoderFromStream(factory, input, NULL,
        WICDecodeMetadataCacheOnDemand, &decoder), 6);

    UINT count = 0, width = 0, height = 0;
    require_success(IWICBitmapDecoder_GetFrameCount(decoder, &count), 7);
    IWICBitmapFrameDecode *frame = NULL;
    require_success(IWICBitmapDecoder_GetFrame(decoder, 0, &frame), 8);
    require_success(IWICBitmapFrameDecode_GetSize(frame, &width, &height), 9);
    if (count != 1 || width != 2 || height != 1) ExitProcess(10);

    BYTE pixels[8] = {0};
    static const BYTE expected_bgra[] = {70, 16, 230, 255, 210, 150, 10, 96};
    require_success(IWICBitmapFrameDecode_CopyPixels(frame, NULL, 8, sizeof(pixels), pixels), 11);
    for (UINT i = 0; i < sizeof(pixels); ++i)
        if (pixels[i] != expected_bgra[i]) ExitProcess(12);

    IWICBitmapFrameDecode_Release(frame);
    IWICBitmapDecoder_Release(decoder);
    IStream_Release(input);
    IWICImagingFactory_Release(factory);
    FreeLibrary(shell);
    FreeLibrary(codec);
    ExitProcess(42);
}
