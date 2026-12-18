/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <objidl.h>
#include <propidl.h>

typedef HRESULT (WINAPI *storage_factory_fn)(ILockBytes *, DWORD, DWORD, IStorage **);
typedef HRESULT (WINAPI *compound_bytes_fn)(HGLOBAL, BOOL, ILockBytes **);

static void check_ole32_compound_storage(void)
{
    HMODULE ole = LoadLibraryW(L"ole32.dll");
    if (!ole) ExitProcess(150);
    compound_bytes_fn make_bytes = (compound_bytes_fn)GetProcAddress(ole, "CreateILockBytesOnHGlobal");
    storage_factory_fn make_storage = (storage_factory_fn)GetProcAddress(ole, "StgCreateDocfileOnILockBytes");
    if (!make_bytes || !make_storage) ExitProcess(151);

    const DWORD direct = STGM_READWRITE | STGM_SHARE_EXCLUSIVE;
    ILockBytes *bytes = NULL;
    IStorage *root = NULL, *child = NULL;
    IStream *stream = NULL;
    if (FAILED(make_bytes(NULL, TRUE, &bytes))) ExitProcess(152);
    if (FAILED(make_storage(bytes, direct | STGM_CREATE | STGM_TRANSACTED, 0, &root)) ||
        !root || FAILED(IStorage_Commit(root, STGC_DEFAULT))) ExitProcess(153);
    IStorage_Release(root);
    if (FAILED(make_storage(bytes, direct | STGM_CREATE, 0, &root)) || !root)
        ExitProcess(154);

    /* Write both a mini-stream and a full sector-chain stream. */
    if (FAILED(IStorage_CreateStorage(root, L"nested", direct | STGM_CREATE, 0, 0, &child)))
        ExitProcess(155);
    unsigned char small[] = {13, 21, 34, 55};
    ULONG count;
    if (FAILED(IStorage_CreateStream(child, L"small", direct | STGM_CREATE, 0, 0, &stream)) ||
        FAILED(IStream_Write(stream, small, sizeof(small), &count)) || count != sizeof(small))
        ExitProcess(156);
    IStream_Release(stream);
    IStorage_Release(child);
    /* Deleting via a transacted child must leave the original stream
     * available to the direct reader after Revert. */
    if (FAILED(IStorage_OpenStorage(root, L"nested", NULL, direct | STGM_TRANSACTED, NULL, 0, &child)) ||
        FAILED(IStorage_DestroyElement(child, L"small")) || FAILED(IStorage_Revert(child)))
        ExitProcess(157);
    IStorage_Release(child);
    if (FAILED(IStorage_OpenStorage(root, L"nested", NULL, direct, NULL, 0, &child)) ||
        FAILED(IStorage_OpenStream(child, L"small", NULL, direct, 0, &stream)))
        ExitProcess(158);
    unsigned char output[16];
    if (FAILED(IStream_Read(stream, output, sizeof(small), &count)) || count != sizeof(small) ||
        output[0] != 13 || output[3] != 55)
        ExitProcess(159);
    IStream_Release(stream);
    IStorage_Release(child);

    if (FAILED(IStorage_CreateStream(root, L"big", direct | STGM_CREATE, 0, 0, &stream)))
        ExitProcess(160);
    unsigned char sector[512];
    for (unsigned int j = 0; j < sizeof(sector); j++) sector[j] = (unsigned char)j;
    for (unsigned int k = 0; k < 10; k++)
        if (FAILED(IStream_Write(stream, sector, sizeof(sector), &count)) || count != sizeof(sector))
            ExitProcess(161);
    LARGE_INTEGER offset = {.QuadPart = 4100};
    if (FAILED(IStream_Seek(stream, offset, STREAM_SEEK_SET, NULL)) ||
        FAILED(IStream_Read(stream, output, sizeof(output), &count)) || count != sizeof(output) ||
        output[0] != 4 || output[15] != 19)
        ExitProcess(162);
    IStream_Release(stream);

    static const GUID property_sets = {0x0000013a, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    IPropertySetStorage *properties = NULL;
    if (IStorage_QueryInterface(root, &property_sets, (void **)&properties) != E_NOINTERFACE || properties)
        ExitProcess(163);
    if (FAILED(IStorage_Commit(root, STGC_DEFAULT))) ExitProcess(164);
    IStorage_Release(root);
    ULARGE_INTEGER zero = {0};
    if (FAILED(ILockBytes_ReadAt(bytes, zero, output, 8, &count)) || count != 8 ||
        output[0] != 0xd0 || output[1] != 0xcf || output[2] != 0x11 || output[7] != 0xe1)
        ExitProcess(165);
    ILockBytes_Release(bytes);
}
