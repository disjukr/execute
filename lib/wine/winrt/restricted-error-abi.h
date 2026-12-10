#pragma once

/* IRestrictedErrorInfo ABI from Wine's restrictederrorinfo.idl. */
typedef struct guest_restricted_error IRestrictedErrorInfo;
typedef struct guest_restricted_error_vtbl {
    HRESULT (WINAPI *QueryInterface)(IRestrictedErrorInfo *,REFIID,void **);
    ULONG (WINAPI *AddRef)(IRestrictedErrorInfo *);
    ULONG (WINAPI *Release)(IRestrictedErrorInfo *);
    HRESULT (WINAPI *GetErrorDetails)(IRestrictedErrorInfo *,BSTR *,HRESULT *,BSTR *,BSTR *);
    HRESULT (WINAPI *GetReference)(IRestrictedErrorInfo *,BSTR *);
} IRestrictedErrorInfoVtbl;
struct guest_restricted_error { const IRestrictedErrorInfoVtbl *lpVtbl; };
