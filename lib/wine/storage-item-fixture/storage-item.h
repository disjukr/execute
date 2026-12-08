/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <inspectable.h>
#include <winstring.h>
#include <stddef.h>

/* ABI from Wine include/windows.storage.idl / Windows.Storage WinMD.
 * The test toolchain does not ship a generated windows.storage.h. */
typedef struct StorageItem StorageItem;
typedef struct { INT64 universal_time; } StorageDateTime;

struct StorageItemVtbl {
    HRESULT (WINAPI *query)(StorageItem *,REFIID,void **);
    ULONG (WINAPI *addref)(StorageItem *);
    ULONG (WINAPI *release)(StorageItem *);
    HRESULT (WINAPI *get_iids)(StorageItem *,ULONG *,IID **);
    HRESULT (WINAPI *get_runtime_class_name)(StorageItem *,HSTRING *);
    HRESULT (WINAPI *get_trust_level)(StorageItem *,TrustLevel *);
    HRESULT (WINAPI *rename_default)(StorageItem *,HSTRING,IInspectable **);
    HRESULT (WINAPI *rename)(StorageItem *,HSTRING,INT32,IInspectable **);
    HRESULT (WINAPI *delete_default)(StorageItem *,IInspectable **);
    HRESULT (WINAPI *delete_with_options)(StorageItem *,INT32,IInspectable **);
    HRESULT (WINAPI *get_basic_props)(StorageItem *,IInspectable **);
    HRESULT (WINAPI *get_name)(StorageItem *,HSTRING *);
    HRESULT (WINAPI *get_path)(StorageItem *,HSTRING *);
    HRESULT (WINAPI *get_attributes)(StorageItem *,UINT32 *);
    HRESULT (WINAPI *get_date_created)(StorageItem *,StorageDateTime *);
    HRESULT (WINAPI *is_of_type)(StorageItem *,INT32,BYTE *);
};
struct StorageItem { const struct StorageItemVtbl *lpVtbl; };

_Static_assert(sizeof(void *)==8 && sizeof(WCHAR)==2,"AMD64 ABI only");
_Static_assert(offsetof(struct StorageItemVtbl,rename_default)==sizeof(IInspectableVtbl),"WinRT base layout");
_Static_assert(offsetof(struct StorageItemVtbl,get_name)==11*8 &&
               offsetof(struct StorageItemVtbl,get_path)==12*8 &&
               offsetof(struct StorageItemVtbl,is_of_type)==15*8,"IStorageItem slots");
static const IID storage_item_iid={0x4207a996,0xca2f,0x42f7,{0xbd,0xe8,0x8b,0x10,0x45,0x7a,0x7f,0x30}};
static const IID storage_fixture_iunknown={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const IID storage_fixture_iinspectable={0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}};
enum StorageItemKind { StorageFileKind=1, StorageFolderKind=2 };

static const WCHAR storage_fixture_file[]=L"C:\\StorageItemProof\\한글 문서.txt";
static const WCHAR storage_fixture_directory[]=L"C:\\StorageItemProof\\자료";
static const WCHAR storage_fixture_missing[]=L"C:\\StorageItemProof\\missing.txt";
static const WCHAR storage_fixture_replaced[]=L"C:\\StorageItemProof\\changed-kind.txt";
