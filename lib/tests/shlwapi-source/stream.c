/* SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <objidl.h>
#include "../../../vendor/wine/include/featurestagingapi.h"

__declspec(dllimport) FEATURE_ENABLED_STATE WINAPI GetFeatureEnabledState(UINT32, FEATURE_CHANGE_TIME);
__declspec(dllimport) void WINAPI SubscribeFeatureStateChangeNotification(
    FEATURE_STATE_CHANGE_SUBSCRIPTION *, FEATURE_STATE_CHANGE_CALLBACK *, void *);
__declspec(dllimport) void WINAPI UnsubscribeFeatureStateChangeNotification(FEATURE_STATE_CHANGE_SUBSCRIPTION);
static void WINAPI unexpected_change(void *context) { ExitProcess(18); }

__declspec(dllimport) IStream *WINAPI SHCreateMemStream(const BYTE *, UINT);
__declspec(dllimport) IStream *WINAPI ShlwapiCreateMemStream(const BYTE *, UINT);
__declspec(dllimport) HRESULT WINAPI SHCreateStreamOnFileEx(const WCHAR *,DWORD,DWORD,BOOL,IStream *,IStream **);

#define REQUIRE(condition, code) do { if (!(condition)) ExitProcess(code); } while (0)

#include "shared-buffer.h"

__declspec(dllimport) LONG WINAPI ReadSetting(LPCWSTR,LPCWSTR,DWORD,DWORD *,void *,DWORD *);
__declspec(dllimport) BOOL WINAPI ReadBool(LPCWSTR,LPCWSTR,BOOL);
__declspec(dllimport) HRESULT WINAPI ReadExactly(IStream *,void *,ULONG);
__declspec(dllimport) HRESULT WINAPI IStream_Reset(IStream *);
__declspec(dllimport) HRESULT WINAPI IStream_Size(IStream *,ULARGE_INTEGER *);
__declspec(dllimport) void WINAPI IUnknown_Set(IUnknown **,IUnknown *);
__declspec(dllimport) void WINAPI IUnknown_AtomicRelease(IUnknown **);
__declspec(dllimport) DWORD WINAPI SHGetValueW(HKEY,LPCWSTR,LPCWSTR,DWORD *,void *,DWORD *);

void start(void)
{
    const WCHAR *key=L"Software\\ExecuteStream";
    DWORD kind=0,value=0,capacity=sizeof(value);
    REQUIRE(!ReadSetting(key,L"machine",0x10,&kind,&value,&capacity) && kind==REG_DWORD &&
            capacity==4 && value==1,91);
    REQUIRE(!ReadBool(key,L"user",TRUE) && ReadBool(key,L"machine",FALSE) &&
            ReadBool(key,L"string",FALSE) && ReadBool(key,L"missing",TRUE) &&
            !ReadBool(key,L"missing",FALSE),92);
    REQUIRE(!SHGetValueW(HKEY_CURRENT_USER,key,L"user",&kind,&value,&capacity) && value==0,93);
    check_shared_buffer_stream();
    FEATURE_STATE_CHANGE_SUBSCRIPTION a, b;
    SubscribeFeatureStateChangeNotification(&a,unexpected_change,NULL);
    SubscribeFeatureStateChangeNotification(&b,unexpected_change,NULL);
    REQUIRE(a && b && a!=b,19);
    REQUIRE(GetFeatureEnabledState(31,FEATURE_CHANGE_TIME_READ)==FEATURE_ENABLED_STATE_DEFAULT,20);
    RecordFeatureUsage(31,1,1,NULL);
    UnsubscribeFeatureStateChangeNotification(a);
    UnsubscribeFeatureStateChangeNotification(b);
    const BYTE initial[] = {1, 2, 3};
    IStream *stream = ShlwapiCreateMemStream(initial, sizeof(initial));
    IStream *empty = SHCreateMemStream(NULL, 0);
    REQUIRE(stream && empty, 1);

    ULONG count;
    BYTE output[4];
    ULARGE_INTEGER measured;
    IUnknown *ref=NULL;
    IUnknown_Set(&ref,(IUnknown *)stream);
    REQUIRE(ref==(IUnknown *)stream && IStream_Size(stream,&measured)==S_OK && measured.QuadPart==3,94);
    IUnknown_AtomicRelease(&ref);
    REQUIRE(!ref && ReadExactly(stream,output,2)==S_OK && output[1]==2 &&
            ReadExactly(stream,output,2)==E_FAIL && !IStream_Reset(stream),95);
    REQUIRE(IStream_Read(stream, output, 4, &count) == S_OK &&
            count == 3 && output[0] == 1 && output[2] == 3, 2);
    REQUIRE(IStream_Read(stream, output, 1, &count) == S_FALSE && !count, 3);
    LARGE_INTEGER origin = {0};
    REQUIRE(IStream_Seek(stream, origin, STREAM_SEEK_SET, NULL) == S_OK, 4);
    ULARGE_INTEGER length = {.QuadPart = 3};
    ULARGE_INTEGER read, written;
    REQUIRE(IStream_CopyTo(stream, empty, length, &read, &written) == S_OK &&
            read.QuadPart == 3 && written.QuadPart == 3, 5);
    STATSTG info;
    REQUIRE(IStream_Stat(empty, &info, STATFLAG_NONAME) == S_OK && info.cbSize.QuadPart == 3, 6);
    length.QuadPart = 0;
    REQUIRE(IStream_SetSize(empty, length) == S_OK, 7);
    length.QuadPart = 4;
    REQUIRE(IStream_SetSize(empty, length) == S_OK, 8);
    REQUIRE(IStream_Seek(empty, origin, STREAM_SEEK_SET, NULL) == S_OK, 9);
    REQUIRE(IStream_Read(empty, output, 4, &count) == S_OK && count == 4 &&
            !(output[0] | output[1] | output[2] | output[3]), 10);
    REQUIRE(!IStream_Release(empty) && !IStream_Release(stream), 11);
    REQUIRE(SHCreateStreamOnFileEx(L"sample.bin",STGM_READ,0,FALSE,NULL,&stream)==S_OK,12);
    LARGE_INTEGER distance = {.QuadPart = -2};
    ULARGE_INTEGER position;
    REQUIRE(IStream_Seek(stream,distance,STREAM_SEEK_END,&position)==S_OK && position.QuadPart==2,13);
    REQUIRE(IStream_Read(stream,output,2,&count)==S_OK && count==2 && output[0]==30 && output[1]==40,14);
    distance.QuadPart = -5;
    REQUIRE(FAILED(IStream_Seek(stream,distance,STREAM_SEEK_CUR,NULL)),15);
    REQUIRE(IStream_Seek(stream,origin,STREAM_SEEK_CUR,&position)==S_OK && position.QuadPart==4,16);
    REQUIRE(!IStream_Release(stream),17);
    ExitProcess(42);
}
