/* Exact IPropertyKeyStore IID and ABI from the Windows SDK projection:
 * https://github.com/microsoft/windows-rs/blob/master/crates/libs/windows/src/Windows/Win32/UI/Shell/mod.rs
 * Local prefix avoids dependence on this interface being present in the
 * older Wine/MinGW headers used to build the capsule. */
#ifndef EXECUTE_PROPERTY_KEY_STORE_ABI_H
#define EXECUTE_PROPERTY_KEY_STORE_ABI_H
#include <propsys.h>

static const IID execute_key_store_iid={0x75bd59aa,0xf23b,0x4963,{0xab,0xa4,0x0b,0x35,0x57,0x52,0xa9,0x1b}};
typedef struct ExecutePropertyKeyStore ExecutePropertyKeyStore;
typedef struct ExecutePropertyKeyStoreVtbl {
    HRESULT (WINAPI *QueryInterface)(ExecutePropertyKeyStore *,REFIID,void **);
    ULONG (WINAPI *AddRef)(ExecutePropertyKeyStore *);
    ULONG (WINAPI *Release)(ExecutePropertyKeyStore *);
    HRESULT (WINAPI *GetKeyCount)(ExecutePropertyKeyStore *,INT *);
    HRESULT (WINAPI *GetKeyAt)(ExecutePropertyKeyStore *,INT,PROPERTYKEY *);
    HRESULT (WINAPI *AppendKey)(ExecutePropertyKeyStore *,const PROPERTYKEY *);
    HRESULT (WINAPI *DeleteKey)(ExecutePropertyKeyStore *,INT);
    HRESULT (WINAPI *IsKeyInStore)(ExecutePropertyKeyStore *,const PROPERTYKEY *);
    HRESULT (WINAPI *RemoveKey)(ExecutePropertyKeyStore *,const PROPERTYKEY *);
} ExecutePropertyKeyStoreVtbl;
struct ExecutePropertyKeyStore { const ExecutePropertyKeyStoreVtbl *lpVtbl; };

#endif
