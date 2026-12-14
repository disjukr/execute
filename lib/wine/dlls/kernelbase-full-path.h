/* SPDX-License-Identifier: GPL-2.0-or-later */
enum { full_path_limit=32767 };
enum full_path_type {
    RtlPathTypeUnknown,RtlPathTypeUncAbsolute,RtlPathTypeDriveAbsolute,RtlPathTypeDriveRelative,
    RtlPathTypeRooted,RtlPathTypeRelative,RtlPathTypeLocalDevice,RtlPathTypeRootLocalDevice
};
#define IS_SEPARATOR(c) ((c)==L'\\'||(c)==L'/')
static UINT full_path_length(const WCHAR *p)
{
    UINT n=0;
    while (p[n]) ++n;
    return n;
}
static void full_path_move(void *dst,const void *src,SIZE_T n)
{
    BYTE *d=dst;
    const BYTE *s=src;
    if ((UINT_PTR)d<(UINT_PTR)s)
        for (SIZE_T i=0;i<n;++i) d[i]=s[i];
    else
        while (n) { --n;d[n]=s[n]; }
}
#include "wine-dos-full-path.inc"

static WCHAR full_path_ascii_lower(WCHAR c) {return c>=L'A'&&c<=L'Z'?c+L'a'-L'A':c;}
static BOOL full_path_is_drive(WCHAR c) {c=full_path_ascii_lower(c);return c>=L'a'&&c<=L'z';}
static BOOL full_path_matches_ascii(const WCHAR *span,UINT n,const WCHAR *expected)
{
    if (n!=full_path_length(expected)) return FALSE;
    for (UINT i=0;i<n;++i) if (full_path_ascii_lower(span[i])!=expected[i]) return FALSE;
    return TRUE;
}
static BOOL full_path_legacy_device(const WCHAR *input,UINT n)
{
    UINT start=0;
    if (n>=2 && input[1]==L':') start=2;
    for (UINT i=start;i<n;++i) if (IS_SEPARATOR(input[i])) start=i+1;
    UINT end=start;
    while (end<n && input[end]!=L'.'&&input[end]!=L':') ++end;
    while(end>start&&input[end-1]==L' ') --end;
    UINT len=end-start;
    const WCHAR *leaf=input+start;
    if (len==4 && ((leaf[3]>=L'1'&&leaf[3]<=L'9')||leaf[3]==0xb9||leaf[3]==0xb2||leaf[3]==0xb3) &&
        (full_path_matches_ascii(leaf,3,L"com")||full_path_matches_ascii(leaf,3,L"lpt"))) return TRUE;
    return full_path_matches_ascii(leaf,len,L"con")||full_path_matches_ascii(leaf,len,L"aux")||
        full_path_matches_ascii(leaf,len,L"nul")||full_path_matches_ascii(leaf,len,L"prn")||
        full_path_matches_ascii(leaf,len,L"conin$")||full_path_matches_ascii(leaf,len,L"conout$");
}
/* Complete two-component UNC root only; nothing here tests membership,
 * existence, or authorization on any drive/share. Ambiguous root grammar
 * is rejected rather than coerced into another namespace. */
static BOOL full_path_unc_mark(const WCHAR *p,UINT n,UINT start,UINT *mark)
{
    UINT i=start;
    for (UINT part=0;part<2;++part) {
        UINT begin=i;
        while (i<n && !IS_SEPARATOR(p[i])) {
            WCHAR c=p[i++];
            if (c<32||c==L':'||c==L'*'||c==L'?'||c==L'"'||c==L'<'||c==L'>'||c==L'|')
                return FALSE;
        }
        if (i==begin||p[i-1]==L'.'||p[i-1]==L' '||(part==0&&i==n)) return FALSE;
        if (i<n) ++i;
    }
    *mark=i;
    return TRUE;
}
static BOOL full_path_extended_tail(const WCHAR *in,UINT n,UINT start,BOOL allow_single_dot)
{
    for (UINT i=start;i<n;) {
        UINT first=i;
        while(i<n&&in[i]!=L'\\') {
            if(in[i]==L'/') return FALSE; /* no alternate namespace spelling */
            ++i;
        }
        UINT count=i-first;
        if ((count==1&&in[first]==L'.'&&!allow_single_dot) ||
            (count==2&&in[first]==L'.'&&in[first+1]==L'.')) return FALSE;
        if (!allow_single_dot && count && (in[i-1]==L'.'||in[i-1]==L' ')) return FALSE;
        if(i<n) ++i;
    }
    return TRUE;
}
/* Take the CWD and per-drive environment value under the same guest PEB
 * lock. The stock guest environment getter takes this lock reentrantly;
 * neither operation does I/O or consults an external provider. */
static DWORD full_path_copy_base(enum full_path_type type,const WCHAR *input,
    WCHAR cwd[GUEST_CWD_CAPACITY],UINT *prefix)
{
    RTL_CRITICAL_SECTION *lock;
    struct guest_current_directory *dir=lock_current_directory(&lock);
    if (!dir) return ERROR_NOT_SUPPORTED;
    DWORD error=ERROR_NOT_SUPPORTED;
    UINT len=dir->length/sizeof(WCHAR);
    if (len<3||!full_path_is_drive(dir->path[0])||dir->path[1]!=L':'||dir->path[2]!=L'\\')
        goto done;
    if (type==RtlPathTypeRooted) {
        cwd[0]=dir->path[0];cwd[1]=L':';*prefix=2;
    } else if (type==RtlPathTypeRelative ||
        (type==RtlPathTypeDriveRelative&&full_path_ascii_lower(input[0])==full_path_ascii_lower(dir->path[0]))) {
        for (UINT i=0;i<len;++i) cwd[i]=dir->path[i];
        *prefix=len;
        if (cwd[len-1]!=L'\\') cwd[(*prefix)++]=L'\\';
    } else if (type==RtlPathTypeDriveRelative) {
        const WCHAR key[]={L'=',input[0],L':',0};
        SetLastError(ERROR_SUCCESS);
        UINT value=GetEnvironmentVariableW(key,cwd,GUEST_CWD_CAPACITY);
        if (!value) {
            if (GetLastError()!=ERROR_ENVVAR_NOT_FOUND) goto done;
            cwd[0]=input[0];cwd[1]=L':';cwd[2]=L'\\';*prefix=3;
        } else {
            if (value<3||value>=GUEST_CWD_CAPACITY||
                full_path_ascii_lower(cwd[0])!=full_path_ascii_lower(input[0])||cwd[1]!=L':'||cwd[2]!=L'\\') goto done;
            for (UINT i=3;i<value;++i)
                if (cwd[i]==L'/'||cwd[i]==L':'||cwd[i]<32) goto done;
            *prefix=value;
            if (cwd[value-1]!=L'\\') cwd[(*prefix)++]=L'\\';
        }
    } else goto done;
    error=ERROR_SUCCESS;
done:
    RtlLeaveCriticalSection(lock);
    return error;
}

static DWORD full_path_derive(const WCHAR *input,UINT n,WCHAR *out)
{
    enum full_path_type type=full_path_dos_type(input);
    UINT mark=0,source=0,prefix=0;
    WCHAR cwd[GUEST_CWD_CAPACITY];
    if (n>=4&&input[0]==L'\\'&&input[1]==L'?'&&input[2]==L'?'&&input[3]==L'\\')
        return ERROR_NOT_SUPPORTED;
    if (type==RtlPathTypeLocalDevice && n>=9 && (input[2]==L'.'||input[2]==L'?') &&
        full_path_matches_ascii(input+4,4,L"pipe") && input[8]==L'\\') {
        mark=9; /* Keep the local NPFS device root during DOS normalization. */
    } else if (type==RtlPathTypeLocalDevice||type==RtlPathTypeRootLocalDevice) {
        if (n<7||input[0]!=L'\\'||input[1]!=L'\\'||input[2]!=L'?'||input[3]!=L'\\')
            return ERROR_NOT_SUPPORTED;
        if (full_path_is_drive(input[4])&&input[5]==L':'&&input[6]==L'\\') {
            if(!full_path_extended_tail(input,n,7,TRUE)) return ERROR_NOT_SUPPORTED;
            mark=7; /* The tested extended-drive subset never walks past the drive root. */
        } else if (n>8&&full_path_matches_ascii(input+4,3,L"unc")&&input[7]==L'\\') {
            if(!full_path_unc_mark(input,n,8,&mark)||!full_path_extended_tail(input,n,8,FALSE)) return ERROR_NOT_SUPPORTED;
        } else return ERROR_NOT_SUPPORTED;
    } else if (type==RtlPathTypeUncAbsolute) {
        if (!full_path_unc_mark(input,n,2,&mark)) return ERROR_NOT_SUPPORTED;
    } else {
        if (full_path_legacy_device(input,n)) return ERROR_NOT_SUPPORTED;
        mark=3;
        if (type==RtlPathTypeDriveAbsolute) {
            if (!full_path_is_drive(input[0])) return ERROR_INVALID_NAME;
        } else {
            if (type==RtlPathTypeDriveRelative) {
                if (!full_path_is_drive(input[0])) return ERROR_INVALID_NAME;
                source=2;
            }
            DWORD error=full_path_copy_base(type,input,cwd,&prefix);
            if (error) return error;
        }
    }
    for (UINT i=0;i<prefix;++i) out[i]=cwd[i];
    for (UINT i=source;i<=n;++i) out[prefix+i-source]=input[i];
    full_path_collapse(out,mark);
    return ERROR_SUCCESS;
}

DWORD WINAPI GetFullPathNameW(const WCHAR *input,DWORD capacity,
    WCHAR *output,WCHAR **part)
{
    if(!input||!*input) return 0; /* pinned Wine: preserve output and file-part */
    if(part) *part=NULL;
    DWORD saved=GetLastError(),error=ERROR_SUCCESS,result=0;
    UINT n=0;
    BOOL nonspace=FALSE;
    while(n<full_path_limit&&input[n]) {if(input[n]!=L' ') nonspace=TRUE;++n;}
    if (n>=full_path_limit) {SetLastError(ERROR_FILENAME_EXCED_RANGE);return 0;}
    if (!nonspace) return 0;
    if (capacity&&!output) {SetLastError(ERROR_INVALID_PARAMETER);return 0;}
    /* One heap scratch for normalized result and a padded alias-safe input.
       The pinned DOS classifier examines up to four WCHARs. */
    HANDLE heap=GetProcessHeap();
    WCHAR *raw=HeapAlloc(heap,0,(n+4+n+GUEST_CWD_CAPACITY+2)*sizeof(WCHAR));
    if (!raw) {SetLastError(ERROR_NOT_ENOUGH_MEMORY);return 0;}
    WCHAR *name=raw,*normalized=raw+n+4;
    for (UINT i=0;i<n;++i) name[i]=input[i];
    for(UINT i=n;i<n+4;++i) name[i]=0;
    error=full_path_derive(name,n,normalized);
    if (!error) {
        UINT size=full_path_length(normalized);
        if(size>=full_path_limit) error=ERROR_FILENAME_EXCED_RANGE;
        else if(capacity<=size) result=size+1;
        else {
            for(UINT i=0;i<=size;++i) output[i]=normalized[i];
            if(part&&size&&!IS_SEPARATOR(output[size-1]))
                for(UINT i=size;i>2;--i)
                    if(output[i-1]==L'\\'){*part=output+i;break;}
            result=size;
        }
    }
    HeapFree(heap,0,raw);
    SetLastError(error?error:saved);
    return result;
}

/* Native UEx wraps the byte-oriented Wine path operation in NTSTATUS
 * and returns the byte count through the final argument. */
NTSTATUS WINAPI ExecuteRtlGetFullPathNameUEx(const WCHAR *name,ULONG byte_capacity,WCHAR *buffer,
                                           WCHAR **part,ULONG *bytes)
{
    if (bytes) *bytes=0;
    if (part) *part=NULL;
    DWORD saved=GetLastError();
    SetLastError(ERROR_SUCCESS);
    const DWORD length=GetFullPathNameW(name,byte_capacity/sizeof(WCHAR),buffer,part);
    const DWORD error=GetLastError();
    SetLastError(saved);
    if (length) {
        if (bytes) *bytes=length*sizeof(WCHAR);
        return STATUS_SUCCESS;
    }
    switch (error) {
    case ERROR_NOT_SUPPORTED: return STATUS_NOT_SUPPORTED;
    case ERROR_NOT_ENOUGH_MEMORY: return STATUS_NO_MEMORY;
    case ERROR_FILENAME_EXCED_RANGE: return (NTSTATUS)0xc0000106; /* STATUS_NAME_TOO_LONG */
    case ERROR_INVALID_PARAMETER: return STATUS_INVALID_PARAMETER;
    default: return (NTSTATUS)0xc0000033; /* STATUS_OBJECT_NAME_INVALID */
    }
}

/* The AMD64 RTL_BUFFER keeps its original storage even after it grows. */
struct guest_rtl_buffer {
    BYTE *data,*initial;
    SIZE_T size,capacity,reserved[2];
};

NTSTATUS WINAPI ExecuteRtlpEnsureBufferSize(ULONG flags,struct guest_rtl_buffer *buffer,SIZE_T needed)
{
    if (!buffer || (flags&~1u)) return STATUS_INVALID_PARAMETER;
    if (needed<=buffer->size) return STATUS_SUCCESS;
    if (buffer->data==buffer->initial && buffer->initial && needed<=buffer->capacity) {
        buffer->size=needed;
        return STATUS_SUCCESS;
    }
    if (!buffer->data && buffer->size && !(flags&1)) return STATUS_INVALID_PARAMETER;
    HANDLE heap=GetProcessHeap();
    BYTE *data=HeapAlloc(heap,0,needed);
    if (!data) return STATUS_NO_MEMORY;
    if (!(flags&1) && buffer->size) full_path_move(data,buffer->data,buffer->size);
    if (buffer->data && buffer->data!=buffer->initial) HeapFree(heap,0,buffer->data);
    buffer->data=data;
    buffer->size=needed;
    return STATUS_SUCCESS;
}

/* The counted UNICODE_STRING is the first member of RTL_UNICODE_STRING_BUFFER.
 * Both supported conversions shorten it in place and retain MaximumLength. */
struct guest_counted_path { USHORT Length,MaximumLength; WCHAR *Buffer; };
NTSTATUS WINAPI ExecuteRtlNtPathNameToDosPathName(ULONG flags,struct guest_counted_path *path,ULONG *kind,WCHAR **part)
{
    if (kind) *kind=0;
    if (flags || !path || path->Length>path->MaximumLength || (path->Length&1) ||
        (path->Length && !path->Buffer)) return STATUS_INVALID_PARAMETER;
    WCHAR *text=path->Buffer;
    UINT count=path->Length/sizeof(WCHAR),remove=0,disposition=1;
    if (count>=4 && full_path_matches_ascii(text,4,L"\\??\\")) {
        if (count>=8 && full_path_matches_ascii(text+4,4,L"unc\\")) {
            disposition=2;
            remove=6;
        } else {
            disposition=3;
            remove=4;
        }
        count-=remove;
        full_path_move(text,text+remove,count*sizeof(WCHAR));
        if (disposition==2) text[0]=L'\\';
        text[count]=0;
        path->Length=count*sizeof(WCHAR);
        if (part && *part) *part=(WCHAR *)((ULONG_PTR)*part-remove*sizeof(WCHAR));
    } else if ((count>=3 && full_path_is_drive(text[0]) && text[1]==L':' && IS_SEPARATOR(text[2])) ||
               (count>=2 && IS_SEPARATOR(text[0]) && IS_SEPARATOR(text[1]))) disposition=4;
    if (kind) *kind=disposition;
    return STATUS_SUCCESS;
}

#undef IS_SEPARATOR
