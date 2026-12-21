/* Compact UCRT FILE adapter for guest file and pipe handles. Guest FILE owns
 * its buffer, descriptor and recursive mutex. Wine's public buffer pointer
 * ABI and fpos operations share this same stream state. */
#include <share.h>
#define CRT_EOF (-1)
#define CRT_WEOF ((wint_t)0xffff)
#define CRT_IOFBF 0
#define CRT_IOLBF 0x40
#define CRT_IONBF 4

/* Wine's msvcrt/file.c places the critical section immediately after FILE.
 * Legacy clients can enter it directly before calling a stdio function. */
#define LEGACY_FILE_FIELDS \
    char *_ptr; \
    int _cnt; \
    char *_base; \
    int _flag, _file, _charbuf, _bufsiz; \
    char *_tmpfname
struct legacy_iobuf { LEGACY_FILE_FIELDS; };
typedef struct compact_file {
    LEGACY_FILE_FIELDS;
    CRITICAL_SECTION lock;
    struct compact_file *next;
    HANDLE handle;
    BYTE mode;
    BYTE direction;
    BOOL owned_buffer;
    BOOL unbuffered;
    BOOL append;
    BOOL text, text_eof;
    unsigned lookahead;
    BOOL standard;
    BOOL descriptor_only;
    int stream_slot;
    HANDLE child;
} compact_file;
#undef LEGACY_FILE_FIELDS
_Static_assert(sizeof(struct legacy_iobuf)==48 && offsetof(struct legacy_iobuf,_file)==28,"MSVCRT FILE ABI");
_Static_assert(offsetof(compact_file,lock)==sizeof(struct legacy_iobuf),"MSVCRT file_crit ABI");

enum { crt_can_read=1, crt_can_write=2, crt_file_eof=8, crt_file_error=16 };
enum { crt_idle, crt_reading, crt_writing };
static CRITICAL_SECTION crt_file_list_lock={.LockCount=-1};
static compact_file *crt_files;
static unsigned crt_next_fd=3;

/* The UCRT stream table starts at 512 and accepts _setmaxstdio values
 * from 3 (stdin, stdout, stderr) to 8192. Descriptors, Win32 handles
 * and other processes have independent namespaces. */
enum { crt_first_stream=3, crt_ucrt_streams=8192 };
static BYTE crt_streams[crt_ucrt_streams];
static int crt_stream_limit=512;

int CDECL _getmaxstdio(void)
{
    EnterCriticalSection(&crt_file_list_lock);
    int result=crt_stream_limit;
    LeaveCriticalSection(&crt_file_list_lock);
    return result;
}

int CDECL _setmaxstdio(int count)
{
    if (!MSVCRT_CHECK_PMT(count>=crt_first_stream && count<=crt_ucrt_streams)) return -1;
    EnterCriticalSection(&crt_file_list_lock);
    for (int i=count;i<crt_stream_limit;i++) {
        if (crt_streams[i]) {
            LeaveCriticalSection(&crt_file_list_lock);
            *_errno()=EBUSY;
            return -1;
        }
    }
    crt_stream_limit=count;
    LeaveCriticalSection(&crt_file_list_lock);
    return count;
}

static BOOL crt_reserve_stream(compact_file *file)
{
    EnterCriticalSection(&crt_file_list_lock);
    for (int i=crt_first_stream;i<crt_stream_limit;i++) {
        if (!crt_streams[i]) {
            crt_streams[i]=1;
            file->stream_slot=i;
            LeaveCriticalSection(&crt_file_list_lock);
            return TRUE;
        }
    }
    LeaveCriticalSection(&crt_file_list_lock);
    *_errno()=EMFILE;
    return FALSE;
}

static void crt_release_stream(compact_file *file)
{
    if (!file->stream_slot) return;
    EnterCriticalSection(&crt_file_list_lock);
    crt_streams[file->stream_slot]=0;
    file->stream_slot=0;
    LeaveCriticalSection(&crt_file_list_lock);
}

static compact_file crt_standard[3]={
    {._file=0,.lock={.LockCount=-1},.mode=crt_can_read,.standard=TRUE},
    {._file=1,.lock={.LockCount=-1},.mode=crt_can_write,.standard=TRUE},
    {._file=2,.lock={.LockCount=-1},.mode=crt_can_write,.unbuffered=TRUE,.standard=TRUE},
};

/* The pre-UCRT FILE array has a public 48-byte stride on AMD64. Code built
 * with the older headers computes stdout and stderr by pointer arithmetic.
 * Keep the bookkeeping in the same compact streams used by __acrt_iob_func.
 * A zero _cnt routes inline getc/putc to the CRT instead of a stale buffer. */
static struct legacy_iobuf legacy_iob[3]={
    {._file=0,._flag=crt_can_read},
    {._file=1,._flag=crt_can_write},
    {._file=2,._flag=crt_can_write},
};
struct legacy_iobuf *CDECL __iob_func(void) { return legacy_iob; }

static compact_file *crt_stream(compact_file *file)
{
    for (unsigned i=0;i<ARRAY_SIZE(legacy_iob);++i)
        if ((void *)file==&legacy_iob[i]) return &crt_standard[i];
    return file;
}

static HANDLE crt_file_handle(compact_file *file)
{
    if (!file->standard) return file->handle;
    static const DWORD ids[]={STD_INPUT_HANDLE,STD_OUTPUT_HANDLE,STD_ERROR_HANDLE};
    if (file->_file<0) return INVALID_HANDLE_VALUE;
    if (!file->handle) {
        HANDLE handle=GetStdHandle(ids[file->_file]);
        if (handle && handle!=INVALID_HANDLE_VALUE) file->handle=handle;
    }
    return file->handle;
}

static BOOL crt_file_io_error(compact_file *file,DWORD error)
{
    file->_flag|=crt_file_error;
    msvcrt_set_errno(error);
    return FALSE;
}

static BOOL crt_file_position(compact_file *file,LONGLONG offset,DWORD origin,LONGLONG *actual)
{
    LARGE_INTEGER moved,value={.QuadPart=offset};
    HANDLE handle=crt_file_handle(file);
    if (!handle || handle==INVALID_HANDLE_VALUE) return crt_file_io_error(file,ERROR_INVALID_HANDLE);
    if (!SetFilePointerEx(handle,value,&moved,origin)) return crt_file_io_error(file,GetLastError());
    if (actual) *actual=moved.QuadPart;
    return TRUE;
}

static DWORD crt_file_read_bytes(compact_file *file,void *dest,DWORD bytes)
{
    DWORD read=0;
    HANDLE handle=crt_file_handle(file);
    if (!handle || handle==INVALID_HANDLE_VALUE) {
        crt_file_io_error(file,ERROR_INVALID_HANDLE);
        return 0;
    }
    if (!ReadFile(handle,dest,bytes,&read,NULL)) {
        if (GetLastError()==ERROR_BROKEN_PIPE) file->_flag|=crt_file_eof;
        else crt_file_io_error(file,GetLastError());
        return 0;
    }
    if (!read && bytes) file->_flag|=crt_file_eof;
    return read;
}

static DWORD crt_file_write_bytes(compact_file *file,const void *source,DWORD bytes)
{
    DWORD written=0;
    HANDLE handle=crt_file_handle(file);
    if (!handle || handle==INVALID_HANDLE_VALUE) {
        crt_file_io_error(file,ERROR_INVALID_HANDLE);
        return 0;
    }
    if (file->append && !crt_file_position(file,0,FILE_END,NULL)) return 0;
    if (!WriteFile(handle,source,bytes,&written,NULL)) {
        crt_file_io_error(file,GetLastError());
        return 0;
    }
    return written;
}

static LONGLONG crt_file_unread(compact_file *file)
{
    return (LONGLONG)file->_cnt + !!file->lookahead;
}

static BOOL crt_file_flush(compact_file *file,BOOL reset_read)
{
    if (file->direction==crt_writing && file->_base && file->_ptr>file->_base) {
        DWORD count=(DWORD)(file->_ptr-file->_base);
        DWORD committed=crt_file_write_bytes(file,file->_base,count);
        if (committed<count) {
            memmove(file->_base,file->_base+committed,count-committed);
            file->_ptr=file->_base+count-committed;
            file->_cnt=file->_bufsiz-(count-committed);
            file->_flag|=crt_file_error;
            return FALSE;
        }
        file->_ptr=file->_base;
        file->_cnt=file->_bufsiz;
    }
    if (file->direction==crt_reading && reset_read) {
        LONGLONG unread=crt_file_unread(file);
        if (unread && !crt_file_position(file,-unread,FILE_CURRENT,NULL)) return FALSE;
        file->lookahead=0;
        file->_ptr=file->_base;
        file->_cnt=0;
    }
    return TRUE;
}

static BOOL crt_file_direction(compact_file *file,BYTE next)
{
    if (file->direction==next) return TRUE;
    if (!crt_file_flush(file,TRUE)) return FALSE;
    if (next==crt_writing && file->append && !crt_file_position(file,0,FILE_END,NULL)) return FALSE;
    file->direction=next;
    file->_flag=(file->_flag&~(crt_can_read|crt_can_write))|
        (next==crt_reading ? crt_can_read : crt_can_write);
    file->_ptr=file->_base;
    file->_cnt=next==crt_writing ? file->_bufsiz : 0;
    return TRUE;
}

static BOOL crt_file_buffer(compact_file *file)
{
    if (file->_base || file->unbuffered) return TRUE;
    file->_base=file->_ptr=malloc(4096);
    if (!file->_base) { *_errno()=ENOMEM; return FALSE; }
    file->_bufsiz=4096;
    file->owned_buffer=TRUE;
    return TRUE;
}

compact_file *CDECL __acrt_iob_func(unsigned index)
{
    return index<ARRAY_SIZE(crt_standard) ? &crt_standard[index] : NULL;
}

int CDECL _fileno(compact_file *file)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file)) return -1;
    EnterCriticalSection(&file->lock);
    int fd=file->_file;
    LeaveCriticalSection(&file->lock);
    return fd;
}

intptr_t CDECL _get_osfhandle(int fd)
{
    HANDLE handle=NULL;
    if (fd>=0 && (unsigned)fd<ARRAY_SIZE(crt_standard)) {
        compact_file *file=&crt_standard[fd];
        EnterCriticalSection(&file->lock);
        handle=crt_file_handle(file);
        LeaveCriticalSection(&file->lock);
    } else if (fd>=0) {
        EnterCriticalSection(&crt_file_list_lock);
        for (compact_file *file=crt_files;file;file=file->next) {
            if (file->_file!=fd) continue;
            handle=file->handle;
            break;
        }
        LeaveCriticalSection(&crt_file_list_lock);
    }
    if (!handle || handle==INVALID_HANDLE_VALUE) {
        *_errno()=EBADF;
        return (intptr_t)INVALID_HANDLE_VALUE;
    }
    return (intptr_t)handle;
}

/* Borrow a descriptor while both its namespace entry and handle stay alive. */
static compact_file *crt_lock_descriptor(int fd)
{
    if (fd>=0 && fd<3) {
        compact_file *file=&crt_standard[fd];
        EnterCriticalSection(&file->lock);
        return file;
    }
    if (fd>=3) {
        EnterCriticalSection(&crt_file_list_lock);
        for (compact_file *file=crt_files;file;file=file->next) {
            if (file->_file==fd) {
                EnterCriticalSection(&file->lock);
                return file;
            }
        }
        LeaveCriticalSection(&crt_file_list_lock);
    }
    *_errno()=EBADF;
    return NULL;
}

static void crt_unlock_descriptor(compact_file *file)
{
    LeaveCriticalSection(&file->lock);
    if (!file->standard) LeaveCriticalSection(&crt_file_list_lock);
}

int CDECL _open_osfhandle(intptr_t value,int flags)
{
    HANDLE handle=(HANDLE)value;
    if (flags&(_O_WTEXT|_O_U16TEXT|_O_U8TEXT)) {
        *_errno()=ENOSYS;
        return -1;
    }
    SetLastError(ERROR_SUCCESS);
    if (GetFileType(handle)==FILE_TYPE_UNKNOWN) {
        msvcrt_set_errno(GetLastError() ? GetLastError() : ERROR_INVALID_HANDLE);
        return -1;
    }
    compact_file *file=calloc(1,sizeof(*file));
    if (!file) return -1;
    file->handle=handle;
    file->descriptor_only=TRUE;
    file->text=!!(flags&_O_TEXT);
    file->append=!!(flags&_O_APPEND);
    file->lock.LockCount=-1;
    EnterCriticalSection(&crt_file_list_lock);
    if (crt_next_fd>INT_MAX) {
        LeaveCriticalSection(&crt_file_list_lock);
        free(file);
        *_errno()=EMFILE;
        return -1;
    }
    const int fd=file->_file=(int)crt_next_fd++;
    file->next=crt_files;
    crt_files=file;
    LeaveCriticalSection(&crt_file_list_lock);
    return fd;
}

LONGLONG CDECL _lseeki64(int fd,LONGLONG offset,int origin)
{
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return -1;
    LONGLONG position=-1;
    if (origin<FILE_BEGIN || origin>FILE_END) *_errno()=EINVAL;
    else {
        if (origin==FILE_CURRENT && file->lookahead) {
            if (offset==INT64_MIN) { *_errno()=EINVAL; crt_unlock_descriptor(file); return -1; }
            --offset;
        }
        if (crt_file_position(file,offset,origin,&position)) {
            file->_flag&=~crt_file_eof;
            file->text_eof=FALSE;
            file->lookahead=0;
        }
    }
    crt_unlock_descriptor(file);
    return position;
}

/* _lseek has a signed 32-bit offset even on Win64. As in Wine, use
 * the same kernel position and text lookahead as its 64-bit counterpart. */
LONG CDECL _lseek(int fd,LONG offset,int origin)
{
    return (LONG)_lseeki64(fd,offset,origin);
}

int CDECL _isatty(int fd)
{
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return 0;
    HANDLE handle=crt_file_handle(file);
    int tty=handle && handle!=INVALID_HANDLE_VALUE && GetFileType(handle)==FILE_TYPE_CHAR;
    crt_unlock_descriptor(file);
    return tty;
}

int CDECL _commit(int fd)
{
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return -1;
    int status=0;
    HANDLE handle=crt_file_handle(file);
    if (!handle || handle==INVALID_HANDLE_VALUE) {
        *_errno()=EBADF;
        status=-1;
    } else if (!FlushFileBuffers(handle)) {
        DWORD error=GetLastError();
        if (error!=ERROR_INVALID_HANDLE) {
            msvcrt_set_errno(error);
            status=-1;
        }
    }
    crt_unlock_descriptor(file);
    return status;
}

LONGLONG CDECL _filelengthi64(int fd)
{
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return -1;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(crt_file_handle(file),&size)) {
        msvcrt_set_errno(GetLastError());
        size.QuadPart=-1;
    }
    crt_unlock_descriptor(file);
    return size.QuadPart;
}

static size_t crt_text_input(compact_file *,BYTE *,size_t,BOOL);

int CDECL _read(int fd,void *buffer,unsigned count)
{
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return -1;
    DWORD bytes=0;
    const HANDLE handle=crt_file_handle(file);
    int result=-1;
    if (!handle || handle==INVALID_HANDLE_VALUE) *_errno()=EBADF;
    else if (MSVCRT_CHECK_PMT(count<=INT_MAX && (buffer || !count))) {
        if (file->text && count) {
            bytes=(DWORD)crt_text_input(file,buffer,count,TRUE);
            if (bytes || !(file->_flag&crt_file_error)) result=(int)bytes;
        } else if (count && file->lookahead) {
            *(BYTE *)buffer=file->lookahead-1;
            file->lookahead=0;
            result=1;
        } else if (!count || ReadFile(handle,buffer,count,&bytes,NULL)) result=(int)bytes;
        else if (GetLastError()==ERROR_BROKEN_PIPE) result=0;
        else msvcrt_set_errno(GetLastError());
    }
    crt_unlock_descriptor(file);
    return result;
}

int CDECL _close(int fd)
{
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return -1;
    const HANDLE handle=crt_file_handle(file);
    const BOOL closed=handle && handle!=INVALID_HANDLE_VALUE && CloseHandle(handle);
    if (!closed) msvcrt_set_errno(handle && handle!=INVALID_HANDLE_VALUE ? GetLastError() : ERROR_INVALID_HANDLE);
    file->handle=INVALID_HANDLE_VALUE;
    file->_file=-1;
    const BOOL descriptor_only=file->descriptor_only;
    if (descriptor_only) {
        compact_file **link=&crt_files;
        while (*link!=file) link=&(*link)->next;
        *link=file->next;
    }
    crt_unlock_descriptor(file);
    if (descriptor_only) free(file);
    return closed ? 0 : -1;
}

int CDECL _setmode(int fd,int mode)
{
    if (mode!=_O_BINARY && mode!=_O_TEXT && mode!=_O_WTEXT &&
        mode!=_O_U16TEXT && mode!=_O_U8TEXT) {
        *_errno()=EINVAL;
        return -1;
    }
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return -1;
    if (file->_file<0) { crt_unlock_descriptor(file); *_errno()=EBADF; return -1; }
    int previous=file->text ? _O_TEXT : _O_BINARY;
    if (mode==_O_BINARY || mode==_O_TEXT) {
        file->text=mode==_O_TEXT;
        file->text_eof=FALSE;
    } else {
        *_errno()=ENOSYS;
        previous=-1;
    }
    crt_unlock_descriptor(file);
    return previous;
}

void CDECL _lock_file(compact_file *file)
{
    file=crt_stream(file);
    if (MSVCRT_CHECK_PMT(file)) EnterCriticalSection(&file->lock);
}

void CDECL _unlock_file(compact_file *file)
{
    file=crt_stream(file);
    if (MSVCRT_CHECK_PMT(file)) LeaveCriticalSection(&file->lock);
}

static size_t crt_file_read_raw(compact_file *file,void *ptr,size_t bytes)
{
    size_t received=0;
    if (!(file->mode&crt_can_read)) { crt_file_io_error(file,ERROR_ACCESS_DENIED); return 0; }
    if (!crt_file_buffer(file) || !crt_file_direction(file,crt_reading)) return 0;
    while (received<bytes) {
        if (file->_cnt>0) {
            size_t span=min(bytes-received,(size_t)file->_cnt);
            memcpy((BYTE *)ptr+received,file->_ptr,span);
            received+=span;
            file->_cnt-=span;
            file->_ptr+=span;
        } else if (file->unbuffered || bytes-received>=(size_t)file->_bufsiz) {
            DWORD count=(DWORD)min(bytes-received,(size_t)INT_MAX);
            DWORD got=crt_file_read_bytes(file,(BYTE *)ptr+received,count);
            if (!got) break;
            received+=got;
        } else {
            file->_cnt=crt_file_read_bytes(file,file->_base,file->_bufsiz);
            file->_ptr=file->_base;
            if (!file->_cnt) break;
        }
    }
    return received;
}

static size_t crt_file_write_raw(compact_file *file,const void *ptr,size_t bytes)
{
    size_t accepted=0;
    if (!(file->mode&crt_can_write)) { crt_file_io_error(file,ERROR_ACCESS_DENIED); return 0; }
    if (!crt_file_buffer(file) || !crt_file_direction(file,crt_writing)) return 0;
    while (accepted<bytes) {
        if (file->unbuffered) {
            DWORD count=(DWORD)min(bytes-accepted,(size_t)INT_MAX);
            DWORD wrote=crt_file_write_bytes(file,(const BYTE *)ptr+accepted,count);
            if (!wrote) break;
            accepted+=wrote;
        } else {
            if (!file->_cnt && !crt_file_flush(file,FALSE)) break;
            size_t span=min(bytes-accepted,(size_t)file->_cnt);
            if (!span) break;
            memcpy(file->_ptr,(const BYTE *)ptr+accepted,span);
            accepted+=span;
            file->_cnt-=span;
            file->_ptr+=span;
        }
    }
    return accepted;
}

/* Keep the FILE buffer in physical bytes. Positions therefore still refer to
 * file offsets when a CRLF pair straddles two fills, or a file switches from
 * binary to text. A pipe cannot seek back after a lone CR, so retain one byte. */
static size_t crt_text_input(compact_file *file,BYTE *out,size_t count,BOOL direct)
{
    if (!count || file->text_eof) return 0;
    size_t total=0;
    do {
        BYTE *block=out+total;
        size_t n=0;
        if (file->lookahead) {
            block[n++]=file->lookahead-1;
            file->lookahead=0;
            if (direct) return 1;
        }
        size_t remaining=count-total-n;
        if (remaining) n+=direct ? crt_file_read_bytes(file,block+n,(DWORD)remaining) :
                                    crt_file_read_raw(file,block+n,remaining);
        if (!n) break;
        for (size_t i=0;i<n;++i) {
            BYTE ch=block[i];
            if (ch==0x1a) {
                file->text_eof=TRUE;
                file->_flag|=crt_file_eof;
                return total;
            }
            if (ch=='\r') {
                if (i+1<n) {
                    if (block[i+1]=='\n') { ch='\n'; ++i; }
                } else {
                    BYTE next;
                    if (direct ? crt_file_read_bytes(file,&next,1) : crt_file_read_raw(file,&next,1)) {
                        if (next=='\n') ch='\n';
                        else if (!direct && file->_base && file->_ptr>file->_base) {
                            --file->_ptr;
                            ++file->_cnt;
                        } else file->lookahead=next+1;
                    } else if (!(file->_flag&crt_file_error)) file->_flag&=~crt_file_eof;
                }
            }
            out[total++]=ch;
        }
        if (direct || (file->_flag&(crt_file_eof|crt_file_error))) break;
    } while (total<count);
    return total;
}

static size_t crt_file_read(compact_file *file,void *ptr,size_t count)
{
    if (file->text) return crt_text_input(file,ptr,count,FALSE);
    if (count && file->lookahead) {
        *(BYTE *)ptr=file->lookahead-1;
        file->lookahead=0;
        return 1+crt_file_read_raw(file,(BYTE *)ptr+1,count-1);
    }
    return crt_file_read_raw(file,ptr,count);
}

static size_t crt_text_output(compact_file *file,const BYTE *data,size_t count,BOOL direct)
{
    size_t total=0;
    while (total<count) {
        const BYTE *start=data+total, *lf=memchr(start,'\n',count-total);
        size_t bytes=lf ? (size_t)(lf-start) : count-total;
        if (bytes) {
            size_t n=direct ? crt_file_write_bytes(file,start,(DWORD)bytes) :
                              crt_file_write_raw(file,start,bytes);
            total+=n;
            if (n<bytes) break;
        }
        if (lf) {
            if ((direct ? crt_file_write_bytes(file,"\r\n",2) :
                          crt_file_write_raw(file,"\r\n",2))!=2) break;
            ++total;
        }
    }
    return total;
}

static size_t crt_file_write(compact_file *file,const void *ptr,size_t count)
{
    if (!file->text) return crt_file_write_raw(file,ptr,count);
    return crt_text_output(file,ptr,count,FALSE);
}

size_t CDECL fread(void *out,size_t size,size_t count,compact_file *file)
{
    file=crt_stream(file);
    if (!size || !count) return 0;
    if (!MSVCRT_CHECK_PMT(file && out && count<=SIZE_MAX/size)) return 0;
    _lock_file(file);
    size_t done=crt_file_read(file,out,size*count)/size;
    _unlock_file(file);
    return done;
}

size_t CDECL fwrite(const void *in,size_t size,size_t count,compact_file *file)
{
    file=crt_stream(file);
    if (!size || !count) return 0;
    if (!MSVCRT_CHECK_PMT(file && in && count<=SIZE_MAX/size)) return 0;
    _lock_file(file);
    size_t done=crt_file_write(file,in,size*count)/size;
    _unlock_file(file);
    return done;
}

int CDECL fgetc(compact_file *file)
{
    unsigned char ch;
    return fread(&ch,1,1,file)==1 ? ch : CRT_EOF;
}

int CDECL fputc(int ch,compact_file *file)
{
    unsigned char byte=ch;
    return fwrite(&byte,1,1,file)==1 ? byte : CRT_EOF;
}

int CDECL putchar(int c)
{
    return fputc(c,__acrt_iob_func(1));
}

int CDECL fputs(const char *str,compact_file *file)
{
    if (!MSVCRT_CHECK_PMT(file && str)) return CRT_EOF;
    SIZE_T length=strlen(str);
    return fwrite(str,1,length,file)==length ? 0 : CRT_EOF;
}

#include "wine-ucrt-puts.inc"

/* Wine's wide stdio entry points use the current CRT locale for text,
 * and transfer unmodified WCHARs on binary streams. */
wint_t CDECL fgetwc(compact_file *file)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file)) return CRT_WEOF;
    _lock_file(file);
    WCHAR ch=CRT_WEOF;
    if (file->text) {
        char byte;
        if (crt_file_read(file,&byte,1)!=1 || mbtowc(&ch,&byte,1)<0) ch=CRT_WEOF;
    } else if (crt_file_read(file,&ch,sizeof(ch))!=sizeof(ch)) ch=CRT_WEOF;
    _unlock_file(file);
    return ch;
}

wint_t CDECL fputwc(wchar_t ch,compact_file *file)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file)) return CRT_WEOF;
    _lock_file(file);
    char bytes[MB_LEN_MAX];
    int n=file->text ? wctomb(bytes,ch) : (int)sizeof(ch);
    BOOL saved=n>0 && crt_file_write(file,file->text ? (const void *)bytes : &ch,n)==(size_t)n;
    _unlock_file(file);
    return saved ? ch : CRT_WEOF;
}

static BOOL crt_file_unget(compact_file *file,const void *bytes,SIZE_T length)
{
    if (!(file->mode&crt_can_read) || file->direction==crt_writing || !crt_file_buffer(file)) return FALSE;
    if (!crt_file_direction(file,crt_reading)) return FALSE;
    if (!file->_base) {
        file->_base=file->_ptr=(char *)&file->_charbuf;
        file->_bufsiz=sizeof(file->_charbuf);
    }
    if (file->lookahead) {
        if (file->_cnt) return FALSE;
        file->_base[file->_bufsiz-1]=file->lookahead-1;
        file->_ptr=file->_base+file->_bufsiz-1;
        file->_cnt=1;
        file->lookahead=0;
    }
    if (file->_ptr-file->_base<(ptrdiff_t)length) {
        if (file->_cnt>file->_bufsiz-(int)length) return FALSE;
        memmove(file->_base+length,file->_ptr,file->_cnt);
        file->_ptr=file->_base+length;
    }
    file->_ptr-=length;
    memcpy(file->_ptr,bytes,length);
    file->_cnt+=length;
    file->_flag&=~crt_file_eof;
    file->text_eof=FALSE;
    return TRUE;
}

int CDECL ungetc(int ch,compact_file *file)
{
    file=crt_stream(file);
    if (ch==CRT_EOF || !MSVCRT_CHECK_PMT(file)) return CRT_EOF;
    unsigned char byte=ch;
    _lock_file(file);
    const BOOL saved=crt_file_unget(file,&byte,1);
    _unlock_file(file);
    return saved ? byte : CRT_EOF;
}

wint_t CDECL ungetwc(wint_t ch,compact_file *file)
{
    file=crt_stream(file);
    if (ch==CRT_WEOF || !MSVCRT_CHECK_PMT(file)) return CRT_WEOF;
    _lock_file(file);
    char bytes[MB_LEN_MAX];
    int n=file->text ? wctomb(bytes,ch) : (int)sizeof(ch);
    BOOL saved=n>0 && crt_file_unget(file,file->text ? (const void *)bytes : &ch,n);
    _unlock_file(file);
    return saved ? ch : CRT_WEOF;
}
int CDECL fflush(compact_file *file)
{
    file=crt_stream(file);
    if (file) {
        _lock_file(file);
        BOOL ok=crt_file_flush(file,TRUE);
        _unlock_file(file);
        return ok ? 0 : CRT_EOF;
    }
    int status=0;
    for (UINT i=0;i<ARRAY_SIZE(crt_standard);++i) {
        file=&crt_standard[i];
        _lock_file(file);
        if (file->direction==crt_writing && !crt_file_flush(file,FALSE)) status=CRT_EOF;
        _unlock_file(file);
    }
    EnterCriticalSection(&crt_file_list_lock);
    for (file=crt_files;file;file=file->next) {
        _lock_file(file);
        if (file->direction==crt_writing && !crt_file_flush(file,FALSE)) status=CRT_EOF;
        _unlock_file(file);
    }
    LeaveCriticalSection(&crt_file_list_lock);
    return status;
}

int CDECL setvbuf(compact_file *file,char *buffer,int mode,size_t count)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file && (mode==CRT_IONBF || mode==CRT_IOFBF || mode==CRT_IOLBF) &&
          (mode==CRT_IONBF || (count>=2 && count<=INT_MAX)))) return -1;
    _lock_file(file);
    if (!crt_file_flush(file,TRUE)) { _unlock_file(file); return -1; }
    if (file->owned_buffer) free(file->_base);
    file->_ptr=file->_base=NULL;
    file->_cnt=file->_bufsiz=0;
    file->owned_buffer=FALSE;
    file->unbuffered=mode==CRT_IONBF;
    file->direction=crt_idle;
    if (!file->unbuffered) {
        file->owned_buffer=buffer==NULL;
        file->_ptr=file->_base=buffer ? buffer : malloc(count);
        if (file->_base) file->_bufsiz=count;
        else *_errno()=ENOMEM;
    }
    int result=file->unbuffered || file->_base ? 0 : -1;
    _unlock_file(file);
    return result;
}

static LONGLONG crt_file_tell(compact_file *file)
{
    LONGLONG position;
    if (!crt_file_position(file,0,FILE_CURRENT,&position)) return -1;
    if (file->direction==crt_reading) return position-crt_file_unread(file);
    if (file->direction==crt_writing && file->_base) return position+(file->_ptr-file->_base);
    return position;
}

LONGLONG CDECL _ftelli64(compact_file *file)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file)) return -1;
    _lock_file(file);
    LONGLONG position=crt_file_tell(file);
    _unlock_file(file);
    return position;
}

LONG CDECL ftell(compact_file *file)
{
    return (LONG)_ftelli64(file);
}

int CDECL _fseeki64(compact_file *file,LONGLONG offset,int whence)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file && whence>=0 && whence<=FILE_END)) return -1;
    _lock_file(file);
    BOOL ok=TRUE;
    if (file->direction==crt_reading && whence==FILE_CURRENT) {
        LONGLONG unread=crt_file_unread(file);
        if (offset<INT64_MIN+unread) { *_errno()=EINVAL; ok=FALSE; }
        else offset-=unread;
    }
    ok=ok && crt_file_flush(file,FALSE) && crt_file_position(file,offset,whence,NULL);
    if (ok) {
        file->direction=crt_idle;
        file->_cnt=0;
        file->_ptr=file->_base;
        file->_flag&=~crt_file_eof;
        file->lookahead=0;
        file->text_eof=FALSE;
    }
    _unlock_file(file);
    return ok ? 0 : -1;
}

int CDECL fseek(compact_file *file,LONG offset,int whence)
{
    return _fseeki64(file,offset,whence);
}

void CDECL clearerr(compact_file *file)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file)) return;
    _lock_file(file);
    file->_flag&=~(crt_file_error|crt_file_eof);
    file->text_eof=FALSE;
    _unlock_file(file);
}

void CDECL rewind(compact_file *file)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file)) return;
    _lock_file(file);
    _fseeki64(file,0,FILE_BEGIN);
    clearerr(file);
    _unlock_file(file);
}

int CDECL fgetpos(compact_file *file,LONGLONG *position)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file && position)) return -1;
    _lock_file(file);
    LONGLONG current=crt_file_tell(file);
    if (current>=0) *position=current;
    _unlock_file(file);
    return current>=0 ? 0 : -1;
}

int CDECL fsetpos(compact_file *file,const LONGLONG *position)
{
    if (!MSVCRT_CHECK_PMT(position)) return -1;
    return _fseeki64(file,*position,FILE_BEGIN);
}

static int crt_file_getc(compact_file *file)
{
    unsigned char ch;
    return crt_file_read(file,&ch,1)==1 ? ch : CRT_EOF;
}

#define FILE compact_file
#include "wine-ucrt-buffer-pointers.inc"
#undef FILE

/* The compact stream uses Wine's mode parser and the same descriptor flags.
 * ccs= requires a separate Unicode codec and BOM policy. */
#define _IOREAD 1
#define _IOWRT 2
#define _IORW 0x80
#define MSVCRT__IOCOMMIT 0x4000
#include "wine-ucrt-file-mode.inc"
#undef _IOREAD
#undef _IOWRT
#undef _IORW
#undef MSVCRT__IOCOMMIT

compact_file *CDECL _wfsopen(const WCHAR *filename,const WCHAR *mode,int share)
{
    if (!MSVCRT_CHECK_PMT(filename && mode && *mode)) return NULL;
    compact_file candidate={.lock={.LockCount=-1},._file=-1};
    int flags=0,stream_flags=0;
    if (msvcrt_get_flags(mode,&flags,&stream_flags)<0) return NULL;
    if (flags&(_O_WTEXT|_O_U16TEXT|_O_U8TEXT|_O_TEMPORARY)) {
        *_errno()=ENOSYS;
        return NULL;
    }
    candidate.mode=flags&_O_RDWR ? crt_can_read|crt_can_write : flags&_O_WRONLY ? crt_can_write : crt_can_read;
    candidate.append=!!(flags&_O_APPEND);
    candidate.text=!(flags&_O_BINARY) && ((flags&_O_TEXT) || MSVCRT__fmode!=_O_BINARY);
    DWORD sharing,disposition=flags&_O_EXCL ? CREATE_NEW : flags&_O_TRUNC ? CREATE_ALWAYS :
                              flags&_O_CREAT ? OPEN_ALWAYS : OPEN_EXISTING;
    switch (share) {
    case _SH_DENYRW: sharing=0; break;
    case _SH_DENYWR: sharing=FILE_SHARE_READ; break;
    case _SH_DENYRD: sharing=FILE_SHARE_WRITE; break;
    case _SH_DENYNO: sharing=FILE_SHARE_READ|FILE_SHARE_WRITE; break;
    case _SH_SECURE: sharing=candidate.mode==crt_can_read ? FILE_SHARE_READ : 0; break;
    default: MSVCRT_INVALID_PMT("invalid share",EINVAL); return NULL;
    }
    DWORD access=(candidate.mode&crt_can_read ? GENERIC_READ : 0)|
        (candidate.mode&crt_can_write ? GENERIC_WRITE : 0);
    compact_file *file=malloc(sizeof(*file));
    if (!file) return NULL;
    *file=candidate;
    if (!crt_reserve_stream(file)) { free(file); return NULL; }
    file->handle=CreateFileW(filename,access,sharing,NULL,disposition,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file->handle==INVALID_HANDLE_VALUE || (file->append && !crt_file_position(file,0,FILE_END,NULL))) {
        msvcrt_set_errno(GetLastError());
        if (file->handle!=INVALID_HANDLE_VALUE) CloseHandle(file->handle);
        crt_release_stream(file);
        free(file);
        return NULL;
    }
    EnterCriticalSection(&crt_file_list_lock);
    if (crt_next_fd>INT_MAX) {
        LeaveCriticalSection(&crt_file_list_lock);
        CloseHandle(file->handle);
        crt_release_stream(file);
        free(file);
        *_errno()=EMFILE;
        return NULL;
    }
    file->_file=(int)crt_next_fd++;
    file->next=crt_files;
    crt_files=file;
    LeaveCriticalSection(&crt_file_list_lock);
    return file;
}

compact_file *CDECL _fsopen(const char *filename,const char *mode,int share)
{
    if (!MSVCRT_CHECK_PMT(filename && mode)) return NULL;
    int np=MultiByteToWideChar(CP_ACP,0,filename,-1,NULL,0);
    int nm=MultiByteToWideChar(CP_ACP,0,mode,-1,NULL,0);
    if (!np || !nm) {
        msvcrt_set_errno(GetLastError());
        return NULL;
    }
    WCHAR *path=malloc(((SIZE_T)np+nm)*sizeof(*path));
    if (!path) return NULL;
    WCHAR *wide_mode=path+np;
    compact_file *result=NULL;
    if (MultiByteToWideChar(CP_ACP,0,filename,-1,path,np) &&
        MultiByteToWideChar(CP_ACP,0,mode,-1,wide_mode,nm))
        result=_wfsopen(path,wide_mode,share);
    else msvcrt_set_errno(GetLastError());
    free(path);
    return result;
}

int CDECL fopen_s(compact_file **out,const char *filename,const char *mode)
{
    if (!MSVCRT_CHECK_PMT(out && filename && mode)) return EINVAL;
    *out=_fsopen(filename,mode,_SH_DENYNO);
    return *out ? 0 : *_errno();
}

/* Wine msvcrt/file.c uses the non-denying sharing mode for _wfopen. */
compact_file *CDECL _wfopen(const WCHAR *path,const WCHAR *mode)
{
    return _wfsopen(path,mode,_SH_DENYNO);
}

int CDECL _wfopen_s(compact_file **out,const WCHAR *filename,const WCHAR *mode)
{
    if (!MSVCRT_CHECK_PMT(out && filename && mode)) return EINVAL;
    *out=_wfopen(filename,mode);
    return *out ? 0 : *_errno();
}

int CDECL fclose(compact_file *file)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file)) return CRT_EOF;
    EnterCriticalSection(&crt_file_list_lock);
    struct compact_file **link=&crt_files;
    while (*link && *link!=file) link=&(*link)->next;
    if (*link) *link=file->next;
    crt_release_stream(file);
    _lock_file(file);
    LeaveCriticalSection(&crt_file_list_lock);
    HANDLE handle=crt_file_handle(file);
    BOOL ok=crt_file_flush(file,FALSE);
    if (!handle || handle==INVALID_HANDLE_VALUE || !CloseHandle(handle)) {
        crt_file_io_error(file,handle && handle!=INVALID_HANDLE_VALUE ? GetLastError() : ERROR_INVALID_HANDLE);
        ok=FALSE;
    }
    if (file->owned_buffer) free(file->_base);
    if (file->child) CloseHandle(file->child);
    if (file->standard) {
        if (file->_file>=0 && file->_file<3) legacy_iob[file->_file]._file=-1;
        file->_file=-1;
        file->handle=NULL;
        file->_ptr=file->_base=NULL;
        file->_cnt=file->_bufsiz=0;
        file->owned_buffer=FALSE;
        file->direction=crt_idle;
    }
    _unlock_file(file);
    if (!file->standard) {
        DeleteCriticalSection(&file->lock);
        free(file);
    }
    return ok ? 0 : CRT_EOF;
}

#include "ucrtbase-descriptors.h"

static int crt_file_format_write(void *context,int count,const char *bytes)
{
    compact_file *file=context;
    return crt_file_write(file,bytes,count)==(size_t)count ? count : -1;
}

int CDECL __stdio_common_vfprintf(UINT64 options,compact_file *file,const char *format,
                                   _locale_t locale,va_list args)
{
    file=crt_stream(file);
    if (!MSVCRT_CHECK_PMT(file && format)) return -1;
    _lock_file(file);
    int result=pf_printf_a(crt_file_format_write,file,format,locale,options&UCRTBASE_PRINTF_MASK,
        arg_clbk_valist,NULL,&args);
    _unlock_file(file);
    return result;
}

#include "wine-ucrt-legacy-file.inc"

int CDECL printf(const char *format,...)
{
    va_list args;
    va_start(args,format);
    int written=__stdio_common_vfprintf(0,__acrt_iob_func(1),format,NULL,args);
    va_end(args);
    return written;
}

int CDECL _write(int fd,const void *buffer,unsigned bytes)
{
    if (!MSVCRT_CHECK_PMT((!bytes || buffer) && bytes<=INT_MAX)) return -1;
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return -1;
    int ret=0;
    if (bytes) {
        ret=file->text ? (int)crt_text_output(file,buffer,bytes,TRUE) : (int)crt_file_write_bytes(file,buffer,bytes);
        if (!ret) ret=-1;
    }
    crt_unlock_descriptor(file);
    return ret;
}
