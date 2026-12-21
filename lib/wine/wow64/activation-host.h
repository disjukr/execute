/* SPDX-License-Identifier: MIT
 * Use the same Wine activation stack and manifest parser in both ABIs. */
struct actctx32 {
    DWORD size,flags,source;
    WORD arch,lang;
    DWORD assembly_dir,resource,application,module;
};
S(CreateActCtxW) {
    const struct actctx32 *in=P(0);
    if (!in || in->size<sizeof(*in)) { SetLastError(ERROR_INVALID_PARAMETER); return -1; }
    ACTCTXW native={sizeof(native),in->flags,ULongToPtr(in->source),in->arch,in->lang,
                    ULongToPtr(in->assembly_dir),ULongToPtr(in->resource),
                    ULongToPtr(in->application),ULongToHandle(in->module)};
    HANDLE result=CreateActCtxW(&native);
    return result==INVALID_HANDLE_VALUE ? -1 : ptr32(result);
}
S(AddRefActCtx) { AddRefActCtx(H(0)); return 0; }
S(ReleaseActCtx) { ReleaseActCtx(H(0)); return 0; }
S(FindActCtxSectionStringW) {
    /* Section payloads use 32-bit offsets in both ABIs. Only the outer
       keyed-data pointers and optional activation handle need narrowing. */
    struct keyed32 {
        DWORD size,version,data,length,global,global_length,base,total,context,roster;
    } *out=P(4);
    ACTCTX_SECTION_KEYED_DATA d={.cbSize=sizeof(d)};
    if (!out || out->size<offsetof(struct keyed32,roster)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!FindActCtxSectionStringW(a[0],P(1),a[2],P(3),&d)) return FALSE;
    out->version=d.ulDataFormatVersion;
    out->data=ptr32(d.lpData);
    out->length=d.ulLength;
    out->global=ptr32(d.lpSectionGlobalData);
    out->global_length=d.ulSectionGlobalDataLength;
    out->base=ptr32(d.lpSectionBase);
    out->total=d.ulSectionTotalLength;
    out->context=ptr32(d.hActCtx);
    if (out->size>=sizeof(*out)) out->roster=d.ulAssemblyRosterIndex;
    return TRUE;
}
S(GetCurrentActCtx) {
    HANDLE current;
    if (!a[0]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!GetCurrentActCtx(&current)) return FALSE;
    *(DWORD *)P(0)=ptr32(current);
    return TRUE;
}
S(ActivateActCtx) {
    ULONG_PTR cookie;
    if (!a[1]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!ActivateActCtx(H(0),&cookie)) return FALSE;
    *(DWORD *)P(1)=ptr32((void *)cookie);
    return TRUE;
}
S(DeactivateActCtx) { return DeactivateActCtx(a[0],a[1]); }

/* The scalar prefix is unchanged. PE32 stores four-byte pointers to the
 * strings immediately following its smaller header, never into the scratch
 * allocation. The assembly record retains LARGE_INTEGER alignment. */
struct context_details32 { DWORD fields[9],paths[3]; };
struct assembly_details32 { DWORD fields[16],paths[4],files,padding; };
struct file_details32 { DWORD fields[3],paths[2]; };
static DWORD context_string32(void *out,const void *source,PCWSTR text)
{
    return text ? ptr32((BYTE *)out+((const BYTE *)text-(const BYTE *)source)) : 0;
}
static BOOL context_details32(UINT *a,DWORD native_size,DWORD size32)
{
    DWORD saved=GetLastError(),*written=P(6);
    SIZE_T bytes=0;
    if (written) *written=0;
    if (QueryActCtxW(a[0],H(1),P(2),a[3],NULL,0,&bytes) ||
        GetLastError()!=ERROR_INSUFFICIENT_BUFFER || bytes<native_size) return FALSE;
    SIZE_T needed=bytes-native_size+size32;
    if (needed>MAXDWORD) { SetLastError(ERROR_ARITHMETIC_OVERFLOW); return FALSE; }
    if (written) *written=(DWORD)needed;
    if (!a[4] || a[5]<needed) return FALSE;
    BYTE *info=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,bytes);
    if (!info) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    SIZE_T result;
    BOOL ok=QueryActCtxW(a[0],H(1),P(2),a[3],info,bytes,&result);
    DWORD error=ok ? saved : GetLastError();
    if (ok) {
        BYTE *data=(BYTE *)P(4)+size32,*src=info+native_size;
        for (SIZE_T i=0;i<bytes-native_size;i++) data[i]=src[i];
        if (a[3]==ActivationContextDetailedInformation) {
            ACTIVATION_CONTEXT_DETAILED_INFORMATION *d=(void *)info;
            struct context_details32 *out=P(4);
            __builtin_memcpy(out->fields,d,sizeof(out->fields));
            out->paths[0]=context_string32(data,src,d->lpRootManifestPath);
            out->paths[1]=context_string32(data,src,d->lpRootConfigurationPath);
            out->paths[2]=context_string32(data,src,d->lpAppDirPath);
        } else if (a[3]==AssemblyDetailedInformationInActivationContext) {
            ACTIVATION_CONTEXT_ASSEMBLY_DETAILED_INFORMATION *d=(void *)info;
            struct assembly_details32 *out=P(4);
            __builtin_memcpy(out->fields,d,sizeof(out->fields));
            out->paths[0]=context_string32(data,src,d->lpAssemblyEncodedAssemblyIdentity);
            out->paths[1]=context_string32(data,src,d->lpAssemblyManifestPath);
            out->paths[2]=context_string32(data,src,d->lpAssemblyPolicyPath);
            out->paths[3]=context_string32(data,src,d->lpAssemblyDirectoryName);
            out->files=d->ulFileCount;
            out->padding=0;
        } else {
            ASSEMBLY_FILE_DETAILED_INFORMATION *d=(void *)info;
            struct file_details32 *out=P(4);
            __builtin_memcpy(out->fields,d,sizeof(out->fields));
            out->paths[0]=context_string32(data,src,d->lpFileName);
            out->paths[1]=context_string32(data,src,d->lpFilePath);
        }
        /* FileInformation returns zero on success, even with a filename. */
        if (written && !result) *written=0;
    }
    HeapFree(GetProcessHeap(),0,info);
    SetLastError(error);
    return ok;
}
S(QueryActCtxW) {
    DWORD *out=P(4),*written=P(6);
    SIZE_T bytes=0;
    BOOL ok;
    switch (a[3]) {
    case ActivationContextBasicInformation: {
        struct { HANDLE handle; DWORD flags; } basic;
        DWORD capacity=out && a[5]>=2*sizeof(DWORD) ? sizeof(basic) : 0;
        ok=QueryActCtxW(a[0],H(1),P(2),a[3],&basic,capacity,&bytes);
        if (written) *written=bytes ? 2*sizeof(DWORD) : 0;
        if (ok) { out[0]=ptr32(basic.handle); out[1]=basic.flags; }
        return ok;
    }
    case ActivationContextDetailedInformation:
        return context_details32(a,sizeof(ACTIVATION_CONTEXT_DETAILED_INFORMATION),sizeof(struct context_details32));
    case AssemblyDetailedInformationInActivationContext:
        return context_details32(a,sizeof(ACTIVATION_CONTEXT_ASSEMBLY_DETAILED_INFORMATION),sizeof(struct assembly_details32));
    case FileInformationInAssemblyOfAssemblyInActivationContext:
        return context_details32(a,sizeof(ASSEMBLY_FILE_DETAILED_INFORMATION),sizeof(struct file_details32));
    default:
        ok=QueryActCtxW(a[0],H(1),P(2),a[3],out,a[5],&bytes);
        if (written) *written=(DWORD)bytes;
        return ok;
    }
}
