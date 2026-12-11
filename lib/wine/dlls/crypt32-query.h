/* Compact certificate-query boundary. No SIP decoder, certificate store, or
 * trust policy is installed. Follow Wine crypt32/object.c's query setup,
 * and check the guest PE's embedded certificate directory before failing closed.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static BOOL read_file_at(HANDLE file, LONGLONG offset, void *data, DWORD size, DWORD *status)
{
    LARGE_INTEGER position;
    DWORD read;
    position.QuadPart = offset;
    if (!SetFilePointerEx(file, position, NULL, FILE_BEGIN) || !ReadFile(file, data, size, &read, NULL))
    {
        *status = GetLastError();
        return FALSE;
    }
    return read == size;
}

static DWORD embedded_certificate_status(const WCHAR *path)
{
    IMAGE_DATA_DIRECTORY security;
    IMAGE_DOS_HEADER dos;
    IMAGE_FILE_HEADER coff;
    LARGE_INTEGER size;
    LONGLONG optional_offset, dir_offset;
    DWORD signature, directories, status;
    WORD magic;
    HANDLE file;

    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return GetLastError();
    status = CRYPT_E_NO_MATCH;
    if (!GetFileSizeEx(file, &size))
    {
        status = GetLastError();
        goto done;
    }
    if (!read_file_at(file, 0, &dos, sizeof(dos), &status) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < (LONG)sizeof(dos) ||
        (LONGLONG)dos.e_lfanew + (LONGLONG)(sizeof(signature) + sizeof(coff)) > size.QuadPart ||
        !read_file_at(file, dos.e_lfanew, &signature, sizeof(signature), &status) || signature != IMAGE_NT_SIGNATURE ||
        !read_file_at(file, (LONGLONG)dos.e_lfanew + sizeof(signature), &coff, sizeof(coff), &status))
        goto done;

    optional_offset = (LONGLONG)dos.e_lfanew + sizeof(signature) + sizeof(coff);
    if (coff.SizeOfOptionalHeader < sizeof(magic) ||
        optional_offset + coff.SizeOfOptionalHeader > size.QuadPart ||
        !read_file_at(file, optional_offset, &magic, sizeof(magic), &status))
        goto done;
    if (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        dir_offset = FIELD_OFFSET(IMAGE_OPTIONAL_HEADER64, DataDirectory);
    else if (magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC)
        dir_offset = FIELD_OFFSET(IMAGE_OPTIONAL_HEADER32, DataDirectory);
    else goto done;

    if (dir_offset + (IMAGE_DIRECTORY_ENTRY_SECURITY + 1) * sizeof(security) > coff.SizeOfOptionalHeader ||
        !read_file_at(file, optional_offset + dir_offset - sizeof(directories), &directories, sizeof(directories), &status) ||
        directories <= IMAGE_DIRECTORY_ENTRY_SECURITY ||
        !read_file_at(file, optional_offset + dir_offset + IMAGE_DIRECTORY_ENTRY_SECURITY * sizeof(security),
                      &security, sizeof(security), &status))
        goto done;

    /* Unlike the other PE directories, the security directory uses a file offset. */
    if (security.VirtualAddress && security.Size >= FIELD_OFFSET(WIN_CERTIFICATE, bCertificate) &&
        (LONGLONG)security.VirtualAddress + security.Size <= size.QuadPart)
        status = ERROR_NOT_SUPPORTED;
done:
    CloseHandle(file);
    return status;
}

BOOL WINAPI CryptQueryObject(DWORD type, const void *object, DWORD content_flags, DWORD format_flags,
                             DWORD flags, DWORD *encoding, DWORD *content, DWORD *format,
                             HCERTSTORE *store, HCRYPTMSG *message, const void **context)
{
    DWORD status = ERROR_NOT_SUPPORTED;

    if (!object || (type != CERT_QUERY_OBJECT_FILE && type != CERT_QUERY_OBJECT_BLOB))
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (store) *store = NULL;
    if (message) *message = NULL;
    if (context) *context = NULL;
    if (format) *format = CERT_QUERY_FORMAT_BINARY;

    /* Wine accepts more object types via SIP and other providers. A missing
     * PE certificate does not establish the absence of a catalog signature. */
    if (type == CERT_QUERY_OBJECT_FILE && content_flags == CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED &&
        (format_flags & CERT_QUERY_FORMAT_FLAG_BINARY) && !flags)
        status = embedded_certificate_status(object);
    SetLastError(status);
    return FALSE;
}

/* Wine allows releasing null objects. This provider creates no objects, so
 * any non-null handle is foreign and cannot safely be dereferenced or freed. */
static BOOL close_absent_object(const void *object)
{
    if (!object) return TRUE;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

BOOL WINAPI CertFreeCertificateContext(PCCERT_CONTEXT context)
{
    return close_absent_object(context);
}

void WINAPI CertFreeCertificateChain(PCCERT_CHAIN_CONTEXT context)
{
    close_absent_object(context);
}

BOOL WINAPI CryptMsgClose(HCRYPTMSG message)
{
    return close_absent_object(message);
}

BOOL WINAPI CertCloseStore(HCERTSTORE store, DWORD flags)
{
    return close_absent_object(store);
}

BOOL WINAPI CryptMsgGetParam(HCRYPTMSG message, DWORD type, DWORD index, void *data, DWORD *size)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

PCCERT_CONTEXT WINAPI CertFindCertificateInStore(HCERTSTORE store, DWORD encoding, DWORD flags,
                                                DWORD type, const void *parameter, PCCERT_CONTEXT previous)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return NULL;
}

BOOL WINAPI CertGetCertificateChain(HCERTCHAINENGINE engine, PCCERT_CONTEXT cert, LPFILETIME time,
                                    HCERTSTORE store, PCERT_CHAIN_PARA params, DWORD flags,
                                    void *reserved, PCCERT_CHAIN_CONTEXT *chain)
{
    if (chain) *chain = NULL;
    SetLastError(cert && params && chain ? ERROR_NOT_SUPPORTED : E_INVALIDARG);
    return FALSE;
}

BOOL WINAPI CertVerifyCertificateChainPolicy(LPCSTR policy, PCCERT_CHAIN_CONTEXT chain,
                                           PCERT_CHAIN_POLICY_PARA params, PCERT_CHAIN_POLICY_STATUS status)
{
    if (status && status->cbSize >= sizeof(*status))
    {
        status->dwError = TRUST_E_SUBJECT_NOT_TRUSTED;
        status->lChainIndex = -1;
        status->lElementIndex = -1;
    }
    SetLastError(chain && params && status ? ERROR_NOT_SUPPORTED : E_INVALIDARG);
    return FALSE;
}
