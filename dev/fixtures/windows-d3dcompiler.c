/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#include "windows-graphics-probe.h"
#include <d3dcompiler.h>

typedef HRESULT (WINAPI *compile_fn)(const void *, SIZE_T, const char *,
    const D3D_SHADER_MACRO *, ID3DInclude *, const char *, const char *,
    UINT, UINT, ID3DBlob **, ID3DBlob **);

void start(void)
{
    HMODULE compiler = load_system_library(L"d3dcompiler_47.dll");
    if (!compiler) ExitProcess(0x01000000 | GetLastError());
    compile_fn compile = (void *)GetProcAddress(compiler, "D3DCompile");
    if (!compile) ExitProcess(0x02000000 | GetLastError());

    static const char shader[] = "float4 main(float4 p : POSITION) : SV_Position { return p; }";
    static const char invalid_shader[] = "float4 main(";
    ID3DBlob *code = NULL, *diagnostics = NULL;
    HRESULT result = compile(shader, sizeof(shader) - 1, "probe.hlsl", NULL, NULL,
        "main", "vs_4_0", 0, 0, &code, &diagnostics);
    if (FAILED(result)) ExitProcess((DWORD)result);
    if (!code || ID3D10Blob_GetBufferSize(code) < 32 ||
        *(const DWORD *)ID3D10Blob_GetBufferPointer(code) != 0x43425844) ExitProcess(3);
    ID3D10Blob_Release(code);
    if (diagnostics) ID3D10Blob_Release(diagnostics);

    code = NULL;
    diagnostics = NULL;
    result = compile(invalid_shader, sizeof(invalid_shader) - 1, "invalid.hlsl", NULL, NULL,
        "main", "vs_4_0", 0, 0, &code, &diagnostics);
    if (SUCCEEDED(result) || code || !diagnostics || !ID3D10Blob_GetBufferSize(diagnostics)) ExitProcess(4);
    ID3D10Blob_Release(diagnostics);
    FreeLibrary(compiler);
    ExitProcess(42);
}
