/* Memory certificate provider for Wine's CertAddEncodedCertificateToStore.
 * Store membership and a caller's references to CERT_CONTEXT are independent.
 * As in Wine, copies in different stores can share immutable decoded data.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct cert_data
{
    DWORD refs;
    CERT_INFO *info;
    BYTE encoded[];
};

struct cert_context
{
    CERT_CONTEXT cert;
    struct cert_data *data;
    struct cert_context *next;
    DWORD refs;
    BOOL member;
};

struct cert_store
{
    struct cert_store *next;
    struct cert_context *contexts;
    DWORD handles;
    DWORD location;
    WCHAR name[1];
};

static SRWLOCK cert_lock = SRWLOCK_INIT;
static struct cert_store standalone;

/* Do not interpret an arbitrary pointer (including a handle from another
 * provider) as one of our stores. All lists are protected by cert_lock. */
static struct cert_store *find_store(HCERTSTORE handle)
{
    struct cert_store *s;
    for (s = standalone.next; s; s = s->next)
        if (s == handle && s->handles) return s;
    SetLastError(ERROR_INVALID_HANDLE);
    return NULL;
}

static struct cert_context *find_context(PCCERT_CONTEXT cert, struct cert_store **owner)
{
    struct cert_store *s;
    struct cert_context *c;
    for (s = &standalone; s; s = s->next)
        for (c = s->contexts; c; c = c->next)
            if (&c->cert == cert && c->refs)
            {
                *owner = s;
                return c;
            }
    SetLastError(ERROR_INVALID_HANDLE);
    return NULL;
}

static void cleanup_store(struct cert_store *s)
{
    struct cert_store **link;
    if (s == &standalone || s->handles || s->contexts || s->location) return;
    for (link = &standalone.next; *link != s; link = &(*link)->next) {}
    *link = s->next;
    CryptMemFree(s);
}

static void cleanup_context(struct cert_store *s, struct cert_context *c)
{
    struct cert_context **link;
    if (c->member || c->refs) return;
    for (link = &s->contexts; *link != c; link = &(*link)->next) {}
    *link = c->next;
    if (!--c->data->refs)
    {
        LocalFree(c->data->info);
        CryptMemFree(c->data);
    }
    CryptMemFree(c);
}

/* Named stores live for this guest process. Never import host credentials
 * or infer trust from a store name. */
static HCERTSTORE open_system_store(LPCWSTR name, DWORD flags)
{
    DWORD location = flags & CERT_SYSTEM_STORE_LOCATION_MASK;
    if (!name || !*name || !location) {
        SetLastError(E_INVALIDARG);
        return NULL;
    }
    if (flags & CERT_STORE_DELETE_FLAG) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    struct cert_store *s;
    AcquireSRWLockExclusive(&cert_lock);
    for (s = standalone.next; s; s = s->next)
        if (s->location == location && !lstrcmpiW(s->name, name)) break;
    if (s && (flags & CERT_STORE_CREATE_NEW_FLAG)) {
        SetLastError(ERROR_FILE_EXISTS);
        s = NULL;
    } else if (s) ++s->handles;
    else if ((flags & CERT_STORE_OPEN_EXISTING_FLAG) && lstrcmpiW(name, L"MY") &&
             lstrcmpiW(name, L"Root") && lstrcmpiW(name, L"CA") && lstrcmpiW(name, L"Trust") &&
             lstrcmpiW(name, L"TrustedPublisher") && lstrcmpiW(name, L"Disallowed")) {
        SetLastError(ERROR_FILE_NOT_FOUND);
    } else {
        s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*s) + wcslen(name) * sizeof(WCHAR));
        if (s) {
            s->handles = 1;
            s->location = location;
            wcscpy(s->name, name);
            s->next = standalone.next;
            standalone.next = s;
        } else SetLastError(ERROR_OUTOFMEMORY);
    }
    ReleaseSRWLockExclusive(&cert_lock);
    return s;
}

HCERTSTORE WINAPI CertOpenStore(LPCSTR provider, DWORD encoding, HCRYPTPROV_LEGACY crypt,
                                DWORD flags, const void *parameter)
{
    struct cert_store *s;
    if (provider == CERT_STORE_PROV_SYSTEM_W ||
        (!IS_INTRESOURCE(provider) && !lstrcmpiA(provider, sz_CERT_STORE_PROV_SYSTEM_W)))
        return open_system_store(parameter, flags);
    if (provider == CERT_STORE_PROV_SYSTEM_A) {
        int count = MultiByteToWideChar(CP_ACP, 0, parameter, -1, NULL, 0);
        if (!count) return NULL;
        WCHAR *name = CryptMemAlloc(count * sizeof(WCHAR));
        if (!name) return NULL;
        s = MultiByteToWideChar(CP_ACP, 0, parameter, -1, name, count)
            ? open_system_store(name, flags) : NULL;
        CryptMemFree(name);
        return s;
    }
    if (provider != CERT_STORE_PROV_MEMORY &&
        (IS_INTRESOURCE(provider) || lstrcmpiA(provider, sz_CERT_STORE_PROV_MEMORY)))
    {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (flags & CERT_STORE_DELETE_FLAG)
    {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return NULL;
    }
    if (!(s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*s))))
    {
        SetLastError(ERROR_OUTOFMEMORY);
        return NULL;
    }
    s->handles = 1;
    AcquireSRWLockExclusive(&cert_lock);
    s->next = standalone.next;
    standalone.next = s;
    ReleaseSRWLockExclusive(&cert_lock);
    return s;
}

HCERTSTORE WINAPI CertDuplicateStore(HCERTSTORE store)
{
    struct cert_store *s;
    AcquireSRWLockExclusive(&cert_lock);
    if ((s = find_store(store))) ++s->handles;
    ReleaseSRWLockExclusive(&cert_lock);
    return s;
}

BOOL WINAPI CertCloseStore(HCERTSTORE store, DWORD flags)
{
    struct cert_store *s;
    struct cert_context *c, *next;
    BOOL ret = TRUE;
    if (!store) return TRUE;
    AcquireSRWLockExclusive(&cert_lock);
    if (!(s = find_store(store))) ret = FALSE;
    else if (!--s->handles)
    {
        BOOL pending = FALSE;
        for (c = s->contexts; c; c = next)
        {
            next = c->next;
            if (!s->location) c->member = FALSE;
            if (flags & CERT_CLOSE_STORE_FORCE_FLAG) c->refs = 0;
            if (c->refs) pending = TRUE;
            cleanup_context(s, c);
        }
        if (pending && (flags & CERT_CLOSE_STORE_CHECK_FLAG))
        {
            SetLastError(CRYPT_E_PENDING_CLOSE);
            ret = FALSE;
        }
        cleanup_store(s);
    }
    ReleaseSRWLockExclusive(&cert_lock);
    return ret;
}

PCCERT_CONTEXT WINAPI CertCreateCertificateContext(DWORD encoding, const BYTE *bytes, DWORD size)
{
    struct cert_context *c;
    struct cert_data *data;
    DWORD decoded = 0;

    if ((encoding & CERT_ENCODING_TYPE_MASK) != X509_ASN_ENCODING || !bytes)
    {
        SetLastError(E_INVALIDARG);
        return NULL;
    }
    if (size < 2 || size > MAX_ENCODED_LEN)
    {
        SetLastError(size < 2 ? CRYPT_E_ASN1_EOD : CRYPT_E_ASN1_LARGE);
        return NULL;
    }
    if (!(data = CryptMemAlloc(sizeof(*data) + size)))
    {
        SetLastError(ERROR_OUTOFMEMORY);
        return NULL;
    }
    /* Decode a stable copy. The size pass and the fill pass must see the
     * same bytes, even if the caller immediately reuses the network buffer. */
    memcpy(data->encoded, bytes, size);
    data->refs = 1;
    data->info = NULL;
    if (!cert_der_valid(data->encoded, size) ||
        !CRYPT_AsnDecodeCert(encoding, X509_CERT_TO_BE_SIGNED, data->encoded, size,
                             CRYPT_DECODE_ALLOC_FLAG, NULL, &data->info, &decoded))
    {
        CryptMemFree(data);
        return NULL;
    }
    if (!(c = CryptMemAlloc(sizeof(*c))))
    {
        LocalFree(data->info);
        CryptMemFree(data);
        SetLastError(ERROR_OUTOFMEMORY);
        return NULL;
    }
    c->cert = (CERT_CONTEXT){encoding, data->encoded, size, data->info, NULL};
    c->data = data;
    c->member = FALSE;
    c->refs = 1;
    AcquireSRWLockExclusive(&cert_lock);
    c->next = standalone.contexts;
    standalone.contexts = c;
    ReleaseSRWLockExclusive(&cert_lock);
    return &c->cert;
}

PCCERT_CONTEXT WINAPI CertDuplicateCertificateContext(PCCERT_CONTEXT cert)
{
    struct cert_store *s;
    struct cert_context *c;
    if (!cert) return NULL;
    AcquireSRWLockExclusive(&cert_lock);
    if ((c = find_context(cert, &s))) ++c->refs;
    ReleaseSRWLockExclusive(&cert_lock);
    return c ? cert : NULL;
}

BOOL WINAPI CertFreeCertificateContext(PCCERT_CONTEXT cert)
{
    struct cert_store *s;
    struct cert_context *c;
    BOOL ret = FALSE;
    if (!cert) return TRUE;
    AcquireSRWLockExclusive(&cert_lock);
    if ((c = find_context(cert, &s)))
    {
        --c->refs;
        cleanup_context(s, c);
        cleanup_store(s);
        ret = TRUE;
    }
    ReleaseSRWLockExclusive(&cert_lock);
    return ret;
}

BOOL WINAPI CertAddCertificateContextToStore(HCERTSTORE store, PCCERT_CONTEXT cert,
                                           DWORD disposition, PCCERT_CONTEXT *result)
{
    struct cert_store *s, *owner;
    struct cert_context *c, *source, *existing = NULL;
    BOOL ret = FALSE;

    if (result) *result = NULL;
    if (disposition < CERT_STORE_ADD_NEW || disposition > CERT_STORE_ADD_NEWER_INHERIT_PROPERTIES)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    AcquireSRWLockExclusive(&cert_lock);
    if (!(source = find_context(cert, &owner))) goto done;
    if (!store)
    {
        c = source;
        goto success;
    }
    if (!(s = find_store(store))) goto done;

    /* Identical DER implies identical NotBefore dates for ADD_NEWER. The
     * memory provider has no additional properties to inherit on replacement. */
    if (disposition != CERT_STORE_ADD_ALWAYS)
    {
        for (existing = s->contexts; existing; existing = existing->next)
            if (existing->member && existing->cert.cbCertEncoded == cert->cbCertEncoded &&
                !memcmp(existing->cert.pbCertEncoded, cert->pbCertEncoded, cert->cbCertEncoded)) break;
        if (existing)
        {
            if (disposition == CERT_STORE_ADD_USE_EXISTING)
            {
                c = existing;
                goto success;
            }
            if (disposition == CERT_STORE_ADD_NEW || disposition == CERT_STORE_ADD_NEWER ||
                disposition == CERT_STORE_ADD_NEWER_INHERIT_PROPERTIES)
            {
                SetLastError(CRYPT_E_EXISTS);
                goto done;
            }
        }
    }
    if (!(c = CryptMemAlloc(sizeof(*c))))
    {
        SetLastError(ERROR_OUTOFMEMORY);
        goto done;
    }
    c->cert = *cert;
    c->cert.hCertStore = store;
    c->data = source->data;
    ++c->data->refs;
    c->member = TRUE;
    c->refs = 0;
    c->next = s->contexts;
    s->contexts = c;
    if (existing)
    {
        existing->member = FALSE;
        cleanup_context(s, existing);
    }
success:
    if (result)
    {
        ++c->refs;
        *result = &c->cert;
    }
    ret = TRUE;
done:
    ReleaseSRWLockExclusive(&cert_lock);
    return ret;
}

PCCERT_CONTEXT WINAPI CertEnumCertificatesInStore(HCERTSTORE store, PCCERT_CONTEXT previous)
{
    struct cert_store *s, *owner;
    struct cert_context *c = NULL, *prev = NULL;
    PCCERT_CONTEXT result = NULL;

    AcquireSRWLockExclusive(&cert_lock);
    s = find_store(store);
    if (previous)
    {
        if (!(prev = find_context(previous, &owner))) goto done;
        if (s == owner && prev->member) c = prev->next;
        else s = NULL;
        --prev->refs;
        cleanup_context(owner, prev);
        cleanup_store(owner);
    }
    else if (s) c = s->contexts;
    if (!s) SetLastError(ERROR_INVALID_HANDLE);
    else
    {
        while (c && !c->member) c = c->next;
        if (!c) SetLastError(CRYPT_E_NOT_FOUND);
        else
        {
            ++c->refs;
            result = &c->cert;
        }
    }
done:
    ReleaseSRWLockExclusive(&cert_lock);
    return result;
}
