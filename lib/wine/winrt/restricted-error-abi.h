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

/* Windows SDK restrictederrorinfo.idl. */
typedef struct guest_language_error ILanguageExceptionErrorInfo;
typedef struct guest_language_error_vtbl {
    HRESULT (WINAPI *QueryInterface)(ILanguageExceptionErrorInfo *,REFIID,void **);
    ULONG (WINAPI *AddRef)(ILanguageExceptionErrorInfo *);
    ULONG (WINAPI *Release)(ILanguageExceptionErrorInfo *);
    HRESULT (WINAPI *GetLanguageException)(ILanguageExceptionErrorInfo *,IUnknown **);
} ILanguageExceptionErrorInfoVtbl;
struct guest_language_error { const ILanguageExceptionErrorInfoVtbl *lpVtbl; };
