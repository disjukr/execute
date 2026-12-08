/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../wine/storage-item-fixture/storage-item.h"

__declspec(dllimport) HRESULT WINAPI ExecuteCreateGuestStorageItemFixture(PCWSTR,REFIID,void **);
__declspec(dllimport) UINT WINAPI ExecuteGuestStorageItemFixtureLiveCount(void);
#define CHECK(x,code) do { if (!(x)) return (code); } while (0)

typedef struct VectorConsumer VectorConsumer;
struct VectorSlots {
    HRESULT (WINAPI *query)(VectorConsumer *,REFIID,void **);
    ULONG (WINAPI *addref)(VectorConsumer *);
    ULONG (WINAPI *release)(VectorConsumer *);
    HRESULT (WINAPI *get_iids)(VectorConsumer *,ULONG *,IID **);
    HRESULT (WINAPI *runtime_name)(VectorConsumer *,HSTRING *);
    HRESULT (WINAPI *trust)(VectorConsumer *,TrustLevel *);
    HRESULT (WINAPI *get_at)(VectorConsumer *,UINT,StorageItem **);
    HRESULT (WINAPI *size)(VectorConsumer *,UINT *);
    HRESULT (WINAPI *view)(VectorConsumer *,void **);
    HRESULT (WINAPI *index_of)(VectorConsumer *,StorageItem *,UINT *,BYTE *);
    HRESULT (WINAPI *set_at)(VectorConsumer *,UINT,StorageItem *);
    HRESULT (WINAPI *insert_at)(VectorConsumer *,UINT,StorageItem *);
    HRESULT (WINAPI *remove_at)(VectorConsumer *,UINT);
    HRESULT (WINAPI *append)(VectorConsumer *,StorageItem *);
};
struct VectorConsumer {
    const struct VectorSlots *lpVtbl;
    StorageItem *entries[2];
    UINT count;
};
_Static_assert(offsetof(struct VectorSlots,append)==0x68,"Measured IVector<T>::Append ABI");

static HRESULT WINAPI append(VectorConsumer *vector,StorageItem *item)
{
    if (!item) return E_INVALIDARG;
    if (vector->count==ARRAYSIZE(vector->entries)) return E_BOUNDS;
    item->lpVtbl->addref(item);
    vector->entries[vector->count++]=item;
    return S_OK;
}
/* The actual C consumer exercises the ABI operation and reference taken
 * by Append, not an activation implementation or a full WinRT vector. */
static const struct VectorSlots vector_vtable={.append=append};

static BOOL equal_hstring(HSTRING string,PCWSTR expected)
{
    UINT32 count=0;
    PCWSTR raw=WindowsGetStringRawBuffer(string,&count);
    if (!raw) return FALSE;
    UINT32 i=0;
    for (;i<count;++i) if (!expected[i] || raw[i]!=expected[i]) return FALSE;
    return !expected[i] && !raw[i];
}
static BOOL equal_guid(REFIID a,REFIID b)
{
    const BYTE *left=(const BYTE *)a,*right=(const BYTE *)b;
    for (unsigned i=0;i<sizeof(IID);++i) if (left[i]!=right[i]) return FALSE;
    return TRUE;
}
static BOOL reject(PCWSTR path,REFIID iid,HRESULT expected)
{
    StorageItem *rejected=(StorageItem *)(UINT_PTR)1;
    return ExecuteCreateGuestStorageItemFixture(path,iid,(void **)&rejected)==expected && !rejected;
}

int start(void)
{
    static const IID other={0x11111111,0x1111,0x1111,{1,1,1,1,1,1,1,1}};
    const HRESULT missing=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    CHECK(!ExecuteGuestStorageItemFixtureLiveCount(),1);
    CHECK(reject(NULL,&storage_item_iid,E_INVALIDARG) &&
          reject(storage_fixture_file,NULL,E_INVALIDARG) &&
          reject(storage_fixture_file,&other,E_NOINTERFACE),2);
    CHECK(reject(L"Z:\\Foreign\\한글 문서.txt",&storage_item_iid,E_ACCESSDENIED) &&
          reject(L"::{20d04fe0-3aea-1069-a2d8-08002b30309d}",&storage_item_iid,E_ACCESSDENIED) &&
          reject(L"C:\\StorageItemProof\\protected.txt",&storage_item_iid,E_ACCESSDENIED) &&
          reject(L"C:\\StorageItemProof\\unknown.txt",&storage_item_iid,E_ACCESSDENIED) &&
          reject(L"C:/StorageItemProof/한글 문서.txt",&storage_item_iid,E_ACCESSDENIED) &&
          reject(L"C:\\StorageItemProof\\..\\StorageItemProof\\한글 문서.txt",&storage_item_iid,E_ACCESSDENIED),3);
    CHECK(reject(storage_fixture_missing,&storage_item_iid,missing) &&
          reject(storage_fixture_replaced,&storage_item_iid,E_ACCESSDENIED),4);

    StorageItem *file=NULL,*folder=NULL;
    HRESULT opened=ExecuteCreateGuestStorageItemFixture(storage_fixture_file,&storage_item_iid,(void **)&file);
    if (FAILED(opened)) return opened;
    CHECK(opened==S_OK && file,5);
    opened=ExecuteCreateGuestStorageItemFixture(storage_fixture_directory,&storage_fixture_iinspectable,
                                               (void **)&folder);
    if (FAILED(opened)) return opened;
    CHECK(opened==S_OK && folder && file!=folder && ExecuteGuestStorageItemFixtureLiveCount()==2,17);
    TrustLevel trust=FullTrust;
    CHECK(file->lpVtbl->get_trust_level(file,&trust)==S_OK && trust==BaseTrust,6);

    StorageItem *identity=NULL,*roundtrip=NULL;
    CHECK(file->lpVtbl->query(file,&storage_fixture_iunknown,(void **)&identity)==S_OK &&
          identity==file &&
          identity->lpVtbl->query(identity,&storage_fixture_iinspectable,(void **)&roundtrip)==S_OK &&
          roundtrip==file && roundtrip->lpVtbl->release(roundtrip)==2 &&
          identity->lpVtbl->release(identity)==1,7);
    identity=(StorageItem *)(UINT_PTR)1;
    CHECK(file->lpVtbl->query(file,&other,(void **)&identity)==E_NOINTERFACE && !identity,8);
    ULONG count=0;
    IID *iids=NULL;
    CHECK(file->lpVtbl->get_iids(file,&count,&iids)==S_OK && count==1 &&
          iids && equal_guid(iids,&storage_item_iid),9);
    CoTaskMemFree(iids);

    HSTRING runtime_name=NULL,file_name=NULL,folder_path=NULL;
    CHECK(file->lpVtbl->get_runtime_class_name(file,&runtime_name)==S_OK &&
          equal_hstring(runtime_name,L"Execute.Fixture.GuestStorageItem") &&
          WindowsDeleteString(runtime_name)==S_OK,10);
    BYTE yes=7,no=7;
    CHECK(file->lpVtbl->is_of_type(file,StorageFileKind,&yes)==S_OK && yes==1 &&
          file->lpVtbl->is_of_type(file,StorageFolderKind,&no)==S_OK && no==0 &&
          folder->lpVtbl->is_of_type(folder,StorageFolderKind,&no)==S_OK && no==1 &&
          folder->lpVtbl->is_of_type(folder,StorageFileKind,&yes)==S_OK && yes==0,11);

    UINT32 attributes=0xdeadbeef;
    StorageDateTime time={123};
    IInspectable *operation=(IInspectable *)(UINT_PTR)1;
    CHECK(file->lpVtbl->get_attributes(file,&attributes)==E_NOTIMPL && attributes==0xdeadbeef &&
          file->lpVtbl->get_date_created(file,&time)==E_NOTIMPL && time.universal_time==123 &&
          file->lpVtbl->get_basic_props(file,&operation)==E_NOTIMPL && !operation,12);

    VectorConsumer retained={.lpVtbl=&vector_vtable};
    CHECK(retained.lpVtbl->append(&retained,file)==S_OK &&
          retained.lpVtbl->append(&retained,folder)==S_OK && retained.count==2 &&
          file->lpVtbl->release(file)==1 && folder->lpVtbl->release(folder)==1,13);
    file=retained.entries[0];
    folder=retained.entries[1];
    CHECK(file->lpVtbl->get_name(file,&file_name)==S_OK && equal_hstring(file_name,L"한글 문서.txt") &&
          folder->lpVtbl->get_path(folder,&folder_path)==S_OK &&
          equal_hstring(folder_path,storage_fixture_directory),14);
    CHECK(file->lpVtbl->release(file)==0 && folder->lpVtbl->release(folder)==0 &&
          !ExecuteGuestStorageItemFixtureLiveCount(),15);
    CHECK(equal_hstring(file_name,L"한글 문서.txt") && equal_hstring(folder_path,storage_fixture_directory) &&
          WindowsDeleteString(file_name)==S_OK && WindowsDeleteString(folder_path)==S_OK,16);
    return 42;
}
