/* Guest device and filesystem queries for Wine kernelbase/volume.c.
 * The guest file provider assigns a volume identity. Never report an NTFS
 * feature (streams, ACLs, compression) solely because the host has it. */
#undef DEVICE_TYPE
#include "winioctl.h"

static NTSTATUS guest_device_error(DWORD error)
{
    switch (error) {
    case ERROR_INVALID_HANDLE: return STATUS_INVALID_HANDLE;
    case ERROR_ACCESS_DENIED: return STATUS_ACCESS_DENIED;
    case ERROR_INVALID_PARAMETER: return STATUS_INVALID_PARAMETER;
    case ERROR_INSUFFICIENT_BUFFER: return STATUS_BUFFER_TOO_SMALL;
    case ERROR_NOT_A_REPARSE_POINT: return STATUS_NOT_A_REPARSE_POINT;
    case ERROR_BROKEN_PIPE: return STATUS_PIPE_BROKEN;
    case ERROR_PIPE_CONNECTED: return STATUS_PIPE_CONNECTED;
    case ERROR_PIPE_NOT_CONNECTED: return STATUS_PIPE_DISCONNECTED;
    case ERROR_PIPE_LISTENING: return STATUS_PIPE_LISTENING;
    case ERROR_NO_DATA: return STATUS_PIPE_EMPTY;
    case ERROR_IO_PENDING: return STATUS_PENDING;
    case ERROR_OPERATION_ABORTED: return STATUS_CANCELLED;
    case ERROR_MORE_DATA: return STATUS_BUFFER_OVERFLOW;
    case ERROR_NOT_FOUND: return STATUS_NOT_FOUND;
    case ERROR_INVALID_FUNCTION: return STATUS_INVALID_DEVICE_REQUEST;
    case ERROR_NOT_SUPPORTED: return STATUS_NOT_SUPPORTED;
    default: return STATUS_UNSUCCESSFUL;
    }
}

static NTSTATUS query_volume(HANDLE file,IO_STATUS_BLOCK *io,void *buffer,ULONG size,FS_INFORMATION_CLASS cls)
{
    DWORD type=GetFileType(file);
    if (type==FILE_TYPE_UNKNOWN) return STATUS_INVALID_HANDLE;
    if (!buffer) return STATUS_ACCESS_VIOLATION;
    io->Information=0;
    switch (cls) {
    case FileFsDeviceInformation: {
        FILE_FS_DEVICE_INFORMATION *device=buffer;
        if (size<sizeof(*device)) return STATUS_INFO_LENGTH_MISMATCH;
        device->DeviceType=type==FILE_TYPE_PIPE ? FILE_DEVICE_NAMED_PIPE :
                           type==FILE_TYPE_CHAR ? FILE_DEVICE_CONSOLE : FILE_DEVICE_DISK;
        device->Characteristics=0;
        io->Information=sizeof(*device);
        return STATUS_SUCCESS;
    }
    case FileFsVolumeInformation: {
        FILE_FS_VOLUME_INFORMATION *volume=buffer;
        BY_HANDLE_FILE_INFORMATION info;
        if (type!=FILE_TYPE_DISK) return STATUS_INVALID_DEVICE_REQUEST;
        if (size<sizeof(*volume)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!GetFileInformationByHandle(file,&info)) return guest_device_error(GetLastError());
        memset(volume,0,sizeof(*volume));
        volume->VolumeSerialNumber=info.dwVolumeSerialNumber;
        io->Information=offsetof(FILE_FS_VOLUME_INFORMATION,VolumeLabel);
        return STATUS_SUCCESS;
    }
    case FileFsAttributeInformation: {
        FILE_FS_ATTRIBUTE_INFORMATION *attr=buffer;
        const SIZE_T header=offsetof(FILE_FS_ATTRIBUTE_INFORMATION,FileSystemName);
        if (size<sizeof(*attr)) return STATUS_INFO_LENGTH_MISMATCH;
        const WCHAR *fs=type==FILE_TYPE_PIPE ? L"NPFS" : L"Execute";
        ULONG bytes=guest_wide_length(fs)*sizeof(WCHAR);
        attr->FileSystemAttributes=FILE_CASE_PRESERVED_NAMES|FILE_UNICODE_ON_DISK;
        attr->MaximumComponentNameLength=255;
        attr->FileSystemNameLength=bytes;
        ULONG copied=min(bytes,(size-header)&~1u);
        memcpy(attr->FileSystemName,fs,copied);
        io->Information=header+copied;
        return copied==bytes ? STATUS_SUCCESS : STATUS_BUFFER_OVERFLOW;
    }
    case FileFsSizeInformation:
    case FileFsFullSizeInformation: {
        WCHAR path[MAX_PATH+4];
        ULARGE_INTEGER available,total,free_bytes;
        if (type!=FILE_TYPE_DISK) return STATUS_INVALID_DEVICE_REQUEST;
        if (size<(cls==FileFsSizeInformation ? sizeof(FILE_FS_SIZE_INFORMATION) :
                                              sizeof(FILE_FS_FULL_SIZE_INFORMATION))) return STATUS_INFO_LENGTH_MISMATCH;
        DWORD n=GetFinalPathNameByHandleW(file,path,ARRAY_SIZE(path),0);
        if (!n) return guest_device_error(GetLastError());
        if (n>=ARRAY_SIZE(path)) return STATUS_NAME_TOO_LONG;
        if (!GetDiskFreeSpaceExW(n>4 && path[2]=='?' ? path+4 : path,&available,&total,&free_bytes))
            return guest_device_error(GetLastError());
        /* The guest volume accounts in 4 KiB pages. */
        if (cls==FileFsSizeInformation) {
            FILE_FS_SIZE_INFORMATION *info=buffer;
            info->TotalAllocationUnits.QuadPart=total.QuadPart/4096;
            info->AvailableAllocationUnits.QuadPart=available.QuadPart/4096;
            info->SectorsPerAllocationUnit=8;
            info->BytesPerSector=512;
            io->Information=sizeof(*info);
        } else {
            FILE_FS_FULL_SIZE_INFORMATION *info=buffer;
            info->TotalAllocationUnits.QuadPart=total.QuadPart/4096;
            info->CallerAvailableAllocationUnits.QuadPart=available.QuadPart/4096;
            info->ActualAvailableAllocationUnits.QuadPart=free_bytes.QuadPart/4096;
            info->SectorsPerAllocationUnit=8;
            info->BytesPerSector=512;
            io->Information=sizeof(*info);
        }
        return STATUS_SUCCESS;
    }
    default: return STATUS_INVALID_INFO_CLASS;
    }
}

NTSTATUS WINAPI execute_query_volume(HANDLE file,IO_STATUS_BLOCK *io,void *buffer,ULONG size,FS_INFORMATION_CLASS cls)
{
    if (!io) return STATUS_ACCESS_VIOLATION;
    DWORD saved=GetLastError();
    NTSTATUS status=query_volume(file,io,buffer,size,cls);
    SetLastError(saved);
    io->Status=status;
    return status;
}

BOOL WINAPI GetVolumePathNameW(const WCHAR *path,WCHAR *root,DWORD length)
{
    WCHAR full[MAX_PATH];
    if (!path || !root) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (length<4) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
    DWORD n=GetFullPathNameW(path,ARRAY_SIZE(full),full,NULL);
    if (!n) return FALSE;
    if (n>=ARRAY_SIZE(full)) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
    if (full[1]!=':' || full[2]!='\\') { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
    memcpy(root,full,3*sizeof(WCHAR));
    root[3]=0;
    return TRUE;
}

static const WCHAR *guest_volume_chr(const WCHAR *s,WCHAR c)
{
    while (*s && *s!=c) ++s;
    return *s==c ? s : NULL;
}

#include "wine-volume.inc"

NTSTATUS WINAPI execute_fs_control(HANDLE file,HANDLE event,PIO_APC_ROUTINE apc,void *context,
        IO_STATUS_BLOCK *io,ULONG code,void *in,ULONG in_len,void *out,ULONG out_len)
{
    if (!io) return STATUS_ACCESS_VIOLATION;
    if (apc) return STATUS_NOT_SUPPORTED;
    DWORD saved=GetLastError(),done=0;
    NTSTATUS status=STATUS_SUCCESS;
    if (code==FSCTL_PIPE_LISTEN || code==FSCTL_PIPE_TRANSCEIVE || code==FSCTL_PIPE_DISCONNECT) {
        unsigned op=code==FSCTL_PIPE_LISTEN ? 7 : code==FSCTL_PIPE_TRANSCEIVE ? 8 : 5;
        BOOL async=(event || context) && op!=5;
        struct {
            DWORD handle,input_len,output_len,done;
            void *input,*output;
            IO_STATUS_BLOCK *status;
            HANDLE event;
        } args={HandleToULong(file),in_len,out_len,0,in,out,async ? io : NULL,event};
        if ((in_len && !in) || (out_len && !out)) return STATUS_ACCESS_VIOLATION;
        DWORD err=GuiRequest(NULL,GUI_PIPE,op,(unsigned *)&args);
        status=err ? guest_device_error(err) : STATUS_SUCCESS;
        if (async) return status; /* the broker owns completion and signaling */
        done=args.done;
    } else if (code==FSCTL_PIPE_IMPERSONATE) {
        /* All local pipe clients use the same guest identity. Only a
         * connected server that actually consumed client data can acquire
         * its impersonation token. There are no host pipe clients. */
        unsigned handle=HandleToULong(file);
        DWORD err=GuiRequest(NULL,GUI_PIPE,13,&handle);
        status=err==ERROR_CANNOT_IMPERSONATE ? STATUS_CANNOT_IMPERSONATE :
            err ? guest_device_error(err) : execute_RtlImpersonateSelf(SecurityImpersonation);
    } else if (code==FSCTL_PIPE_PEEK) {
        FILE_PIPE_PEEK_BUFFER *peek=out;
        const ULONG header=offsetof(FILE_PIPE_PEEK_BUFFER,Data);
        if (!peek || out_len<header) return STATUS_BUFFER_TOO_SMALL;
        if (!PeekNamedPipe(file,peek->Data,out_len-header,&done,&peek->ReadDataAvailable,NULL))
            status=guest_device_error(GetLastError());
        else {
            peek->NamedPipeState=FILE_PIPE_CONNECTED_STATE;
            peek->NumberOfMessages=0;
            peek->MessageLength=0;
            if (done<peek->ReadDataAvailable) status=STATUS_BUFFER_OVERFLOW;
            done+=header;
        }
    } else if (!DeviceIoControl(file,code,in,in_len,out,out_len,&done,NULL)) {
        status=guest_device_error(GetLastError());
    }
    io->Status=status;
    io->Information=done;
    if (event && !SetEvent(event)) status=STATUS_INVALID_HANDLE;
    SetLastError(saved);
    return status;
}

static NTSTATUS guest_set_pipe_information(HANDLE file,IO_STATUS_BLOCK *io,FILE_PIPE_INFORMATION *info,
                                            ULONG size,FILE_INFORMATION_CLASS kind)
{
    unsigned args[]={HandleToULong(file),info->ReadMode*2+info->CompletionMode};
    DWORD error=GuiRequest(NULL,GUI_PIPE,6,args);
    io->Information=0;
    return io->Status=error ? guest_device_error(error) : STATUS_SUCCESS;
}

#include "wine-named-pipes.inc"

NTSTATUS WINAPI execute_cancel_synchronous(HANDLE thread,IO_STATUS_BLOCK *target,IO_STATUS_BLOCK *io)
{
    if (!io) return STATUS_ACCESS_VIOLATION;
    DWORD saved=GetLastError(),tid=GetThreadId(thread);
    NTSTATUS status=STATUS_INVALID_HANDLE;
    if (tid) {
        DWORD error=GuiRequest(NULL,GUI_PIPE,4,(unsigned *)&tid);
        status=error ? guest_device_error(error) : STATUS_SUCCESS;
    }
    io->Status=status;
    io->Information=0;
    SetLastError(saved);
    return status;
}
