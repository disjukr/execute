/* Exercise the same OLE ABI inside a PE32 and a PE32+ guest. */
#define COBJMACROS
#include <windows.h>
#include <ole2.h>

static const IID moniker_id = {15, 0, 0, {0xc0,0,0,0,0,0,0,0x46}};
#define LOAD(name) __typeof__(&name) p##name = (void *)GetProcAddress(dll, #name); if (!p##name) ExitProcess(130)
#define CHECK(x, code) do { if (!(x)) ExitProcess(code); } while (0)

void start(void)
{
    HMODULE dll = LoadLibraryW(L"ole32.dll");
    LOAD(CoInitialize);
    LOAD(CoUninitialize);
    LOAD(GetRunningObjectTable);
    LOAD(CreateBindCtx);
    LOAD(CreateItemMoniker);
    LOAD(CreateGenericComposite);
    LOAD(CreateStreamOnHGlobal);
    LOAD(OleSaveToStream);
    LOAD(OleLoadFromStream);
    LOAD(StgCreateDocfile);
    LOAD(WriteClassStg);
    LOAD(ReadClassStg);
    IRunningObjectTable *rot, *other;
    IBindCtx *context;
    IMoniker *name, *alias, *first, *restored, *composite;
    IUnknown *found;
    IEnumMoniker *iter;
    FILETIME stamp = { 5678, 1234 }, copy;
    DWORD cookie, duplicate;
    ULONG fetched;
    IStorage *storage;
    IStream *stream;
    LARGE_INTEGER start = {0};
    CLSID id;

    CHECK(pGetRunningObjectTable(1, &rot) == E_UNEXPECTED, 131);
    CHECK(SUCCEEDED(pCoInitialize(NULL)) && !pGetRunningObjectTable(0, &rot), 132);
    CHECK(!pCreateBindCtx(0, &context) && !IBindCtx_GetRunningObjectTable(context, &other), 133);
    IBindCtx_Release(context);
    CHECK(!pCreateItemMoniker(L"!", L"Doc\xBB38", &name) &&
          !pCreateItemMoniker(L"!", L"dOC\xBB38", &alias), 134);
    CHECK(IRunningObjectTable_IsRunning(rot, name) == S_FALSE &&
          IRunningObjectTable_GetObject(rot, alias, &found) == MK_E_UNAVAILABLE && !found, 135);
    CHECK(!IRunningObjectTable_Register(rot, ROTFLAGS_REGISTRATIONKEEPSALIVE,
          (IUnknown *)name, name, &cookie) && cookie, 136);
    CHECK(!IRunningObjectTable_GetObject(other, alias, &found) && found == (IUnknown *)name, 137);
    IUnknown_Release(found);
    CHECK(!IRunningObjectTable_NoteChangeTime(rot, cookie, &stamp) &&
          !IRunningObjectTable_GetTimeOfLastChange(other, alias, &copy) &&
          copy.dwLowDateTime == 5678 && copy.dwHighDateTime == 1234, 138);
    CHECK(IRunningObjectTable_Register(other, 0, (IUnknown *)alias, alias, &duplicate) ==
          MK_S_MONIKERALREADYREGISTERED && cookie != duplicate, 139);
    CHECK(!IRunningObjectTable_Revoke(rot, duplicate) && !IRunningObjectTable_IsRunning(rot, alias), 140);
    CHECK(!IRunningObjectTable_EnumRunning(rot, &iter) && !IRunningObjectTable_Revoke(rot, cookie), 141);
    CHECK(!IEnumMoniker_Next(iter, 1, &first, &fetched) && fetched == 1 && !IMoniker_IsEqual(first, alias), 142);
    IMoniker_Release(first);
    CHECK(IEnumMoniker_Next(iter, 1, &first, &fetched) == S_FALSE && !fetched, 143);
    IEnumMoniker_Release(iter);
    CHECK(IRunningObjectTable_IsRunning(other, alias) == S_FALSE, 144);

    CHECK(!pStgCreateDocfile(NULL, STGM_CREATE|STGM_READWRITE|STGM_SHARE_EXCLUSIVE|STGM_DELETEONRELEASE, 0, &storage), 145);
    CHECK(!pWriteClassStg(storage, &moniker_id) && !pReadClassStg(storage, &id) && id.Data1 == 15, 146);
    IStorage_Release(storage);
    CHECK(!pCreateGenericComposite(name, alias, &composite), 147);
    CHECK(!pCreateStreamOnHGlobal(NULL, TRUE, &stream) &&
          !pOleSaveToStream((IPersistStream *)composite, stream) &&
          !IStream_Seek(stream, start, STREAM_SEEK_SET, NULL), 148);
    CHECK(!pOleLoadFromStream(stream, &moniker_id, (void **)&restored), 149);
    CHECK(!IMoniker_IsEqual(composite, restored), 150);
    IMoniker_Release(restored);
    CHECK(pOleLoadFromStream(stream, &moniker_id, (void **)&restored) == STG_E_READFAULT && !restored, 151);
    IStream_Release(stream);
    IMoniker_Release(composite);
    IMoniker_Release(alias);
    IMoniker_Release(name);
    IRunningObjectTable_Release(other);
    IRunningObjectTable_Release(rot);
    pCoUninitialize();
    ExitProcess(42);
}
