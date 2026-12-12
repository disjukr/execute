/* SPDX-License-Identifier: GPL-2.0-or-later */

typedef struct test_buffer test_buffer;
__declspec(dllimport) HRESULT WINAPI SHCreateMemoryStreamOnSharedBuffer(test_buffer *, UINT, IStream **);

struct test_buffer_vtable
{
    HRESULT (WINAPI *query)(test_buffer *, REFIID, void **);
    ULONG (WINAPI *addref)(test_buffer *);
    ULONG (WINAPI *release)(test_buffer *);
    HRESULT (WINAPI *get_buffer)(test_buffer *, BYTE **);
};

struct test_buffer
{
    const struct test_buffer_vtable *vtable;
    ULONG refs;
    HRESULT status;
    BYTE bytes[4];
};

static HRESULT WINAPI buffer_query(test_buffer *buffer, REFIID iid, void **out)
{
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI buffer_addref(test_buffer *buffer) { return ++buffer->refs; }
static ULONG WINAPI buffer_release(test_buffer *buffer) { return --buffer->refs; }

static HRESULT WINAPI buffer_get(test_buffer *buffer, BYTE **data)
{
    *data = buffer->bytes;
    return buffer->status;
}

static void check_shared_buffer_stream(void)
{
    static const struct test_buffer_vtable vtable = {buffer_query, buffer_addref, buffer_release, buffer_get};
    test_buffer buffer = {&vtable, 1, S_OK, {10, 20, 30, 40}};
    IStream *stream, *clone;
    STATSTG stat;
    BYTE out[4];
    ULONG count = 99;
    LARGE_INTEGER offset = {.QuadPart = 1};
    ULARGE_INTEGER size = {.QuadPart = 3}, position;

    REQUIRE(SHCreateMemoryStreamOnSharedBuffer(&buffer, 3, &stream) == S_OK && buffer.refs == 2, 21);
    REQUIRE(IStream_Stat(stream, &stat, STATFLAG_NONAME) == S_OK, 22);
    REQUIRE(stat.cbSize.QuadPart == 3, 96);
    REQUIRE(stat.type == STGTY_STREAM, 97);
    REQUIRE(stat.grfMode == STGM_READ, 98);
    REQUIRE(IStream_Write(stream, "x", 1, &count) == STG_E_ACCESSDENIED && !count, 23);
    REQUIRE(IStream_SetSize(stream, size) == STG_E_ACCESSDENIED && IStream_Commit(stream, 0) == S_OK, 24);
    REQUIRE(IStream_Seek(stream, offset, STREAM_SEEK_SET, NULL) == S_OK, 25);
    REQUIRE(IStream_Clone(stream, &clone) == S_OK && buffer.refs == 2, 26);
    buffer.bytes[1] = 60;
    REQUIRE(IStream_Read(stream, out, 1, &count) == S_OK && count == 1 && out[0] == 60, 27);
    REQUIRE(!IStream_Release(stream) && buffer.refs == 2, 28);
    offset.QuadPart = 0;
    REQUIRE(IStream_Seek(clone, offset, STREAM_SEEK_CUR, &position) == S_OK && position.QuadPart == 1, 29);
    REQUIRE(IStream_Read(clone, out, sizeof(out), &count) == S_OK &&
            count == 2 && out[0] == 60 && out[1] == 30, 30);
    REQUIRE(IStream_Read(clone, out, 1, &count) == S_FALSE && !count, 31);
    static const IID view_id={0xed3071e9,0xf556,0x4c46,{0x92,0x94,0x66,0x40,0xc8,0xc7,0x52,0x81}};
    IUnknown *view=NULL;
    REQUIRE(IStream_QueryInterface(clone,&view_id,(void **)&view)==S_OK && view, 110);
    REQUIRE(IStream_Release(clone)==1 && buffer.refs==2, 111);
    typedef HRESULT (WINAPI *view_data)(IUnknown *,UINT *,BYTE **);
    BYTE *data=NULL;
    UINT length=0;
    REQUIRE(((view_data *)view->lpVtbl)[3](view,&length,&data)==S_OK, 112);
    REQUIRE(length==3 && data==buffer.bytes && data[1]==60, 113);
    REQUIRE(!IUnknown_Release(view) && buffer.refs == 1, 32);
    buffer.status = E_ACCESSDENIED;
    stream = (IStream *)&buffer;
    REQUIRE(SHCreateMemoryStreamOnSharedBuffer(&buffer, 3, &stream) == E_ACCESSDENIED &&
            !stream && buffer.refs == 1, 33);
}
