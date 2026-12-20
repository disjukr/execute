/* UCRT descriptors and child streams backed by the guest handle table.
 * Follows Wine msvcrt/file.c and process.c, using compact_file for both
 * raw descriptors and streams. No host C runtime or system shell is used. */
long CDECL _tell(int fd)
{
    LONGLONG pos=_lseeki64(fd,0,FILE_CURRENT);
    if (pos>LONG_MAX) { *_errno()=EOVERFLOW; return -1; }
    return (long)pos;
}

static HANDLE crt_duplicate_fd(int fd,int *flags)
{
    compact_file *file=crt_lock_descriptor(fd);
    if (!file) return INVALID_HANDLE_VALUE;
    *flags=(file->text ? _O_TEXT : _O_BINARY)|(file->append ? _O_APPEND : 0);
    HANDLE copy=INVALID_HANDLE_VALUE,src=crt_file_handle(file);
    if (!src || src==INVALID_HANDLE_VALUE) *_errno()=EBADF;
    else if (!DuplicateHandle(GetCurrentProcess(),src,GetCurrentProcess(),&copy,0,TRUE,DUPLICATE_SAME_ACCESS))
        msvcrt_set_errno(GetLastError());
    crt_unlock_descriptor(file);
    return copy;
}

int CDECL _dup(int fd)
{
    int flags;
    HANDLE handle=crt_duplicate_fd(fd,&flags);
    if (handle==INVALID_HANDLE_VALUE) return -1;
    int result=_open_osfhandle((intptr_t)handle,flags);
    if (result<0) CloseHandle(handle);
    return result;
}

int CDECL _dup2(int fd,int dest)
{
    if (dest<0 || dest>=8192) { *_errno()=EBADF; return -1; }
    if (fd==dest) return _get_osfhandle(fd)==(intptr_t)INVALID_HANDLE_VALUE ? -1 : 0;
    int flags;
    HANDLE copy=crt_duplicate_fd(fd,&flags);
    if (copy==INVALID_HANDLE_VALUE) return -1;
    compact_file *file;
    if (dest<3) file=&crt_standard[dest];
    else {
        EnterCriticalSection(&crt_file_list_lock);
        for (file=crt_files;file && file->_file!=dest;file=file->next) {}
        if (!file) {
            file=calloc(1,sizeof(*file));
            if (!file) {
                LeaveCriticalSection(&crt_file_list_lock);
                CloseHandle(copy);
                *_errno()=ENOMEM;
                return -1;
            }
            file->lock.LockCount=-1;
            file->descriptor_only=TRUE;
            file->next=crt_files;
            crt_files=file;
            if ((unsigned)dest>=crt_next_fd) crt_next_fd=dest+1;
        }
    }
    EnterCriticalSection(&file->lock);
    HANDLE old=crt_file_handle(file);
    if (old && old!=INVALID_HANDLE_VALUE) {
        crt_file_flush(file,FALSE);
        CloseHandle(old);
    }
    file->_file=dest;
    file->handle=copy;
    file->lookahead=0;
    file->text_eof=FALSE;
    file->text=!!(flags&_O_TEXT);
    file->append=!!(flags&_O_APPEND);
    file->direction=crt_idle;
    file->_flag=0;
    file->_cnt=0;
    file->_ptr=file->_base;
    if (dest<3) {
        static const DWORD ids[]={STD_INPUT_HANDLE,STD_OUTPUT_HANDLE,STD_ERROR_HANDLE};
        SetStdHandle(ids[dest],copy);
    }
    crt_unlock_descriptor(file);
    return 0;
}

int CDECL _pipe(int *fds,unsigned size,int mode)
{
    if (!MSVCRT_CHECK_PMT(fds && !(mode & ~(_O_NOINHERIT|_O_BINARY|_O_TEXT)) &&
            (mode & (_O_BINARY|_O_TEXT))!=(_O_BINARY|_O_TEXT))) return -1;
    fds[0]=fds[1]=-1;
    HANDLE input,output;
    SECURITY_ATTRIBUTES attr={sizeof(attr),NULL,!(mode&_O_NOINHERIT)};
    if (!CreatePipe(&input,&output,&attr,size)) {
        msvcrt_set_errno(GetLastError());
        return -1;
    }
    int r=_open_osfhandle((intptr_t)input,mode);
    int w=r<0 ? -1 : _open_osfhandle((intptr_t)output,mode);
    if (w<0) {
        if (r<0) CloseHandle(input);
        else _close(r);
        CloseHandle(output);
        return -1;
    }
    fds[0]=r;
    fds[1]=w;
    return 0;
}

int CDECL _getch(void)
{
    unsigned char ch;
    return _read(0,&ch,1)==1 ? ch : CRT_EOF;
}

/* As in Wine _wpopen, pass only the child side of a unidirectional pipe
 * to the command interpreter and reap that process in _pclose. */
compact_file *CDECL _wpopen(const WCHAR *command,const WCHAR *mode)
{
    if (!MSVCRT_CHECK_PMT(command && mode)) return NULL;
    while (*mode==' ') ++mode;
    BOOL read=*mode=='r';
    if (!read && *mode!='w') { *_errno()=EINVAL; return NULL; }
    ++mode;
    BOOL text=*mode=='t' || (*mode!='b' && MSVCRT__fmode!=_O_BINARY);
    if (*mode=='t' || *mode=='b') ++mode;
    while (*mode==' ') ++mode;
    if (*mode) { *_errno()=EINVAL; return NULL; }
    WCHAR shell[MAX_PATH];
    DWORD n=GetEnvironmentVariableW(L"COMSPEC",shell,ARRAY_SIZE(shell));
    if (!n) {
        n=GetSystemDirectoryW(shell,ARRAY_SIZE(shell));
        if (!n || n+9>ARRAY_SIZE(shell)) { *_errno()=ENOENT; return NULL; }
        memcpy(shell+n,L"\\cmd.exe",9*sizeof(WCHAR));
        n+=8;
    }
    size_t len=wcslen(command);
    if (n>=ARRAY_SIZE(shell) || len>32767-n-8) { *_errno()=E2BIG; return NULL; }
    WCHAR *line=malloc((len+n+8)*sizeof(WCHAR));
    if (!line) return NULL;
    line[0]='"';
    memcpy(line+1,shell,n*sizeof(WCHAR));
    memcpy(line+1+n,L"\" /c ",5*sizeof(WCHAR));
    memcpy(line+6+n,command,(len+1)*sizeof(WCHAR));
    STARTUPINFOW si={.cb=sizeof(si),.dwFlags=STARTF_USESTDHANDLES};
    PROCESS_INFORMATION pi;
    HANDLE ends[2];
    SECURITY_ATTRIBUTES sa={sizeof(sa),NULL,TRUE};
    if (!CreatePipe(&ends[0],&ends[1],&sa,0)) {
        msvcrt_set_errno(GetLastError());
        free(line);
        return NULL;
    }
    HANDLE local=ends[!read],remote=ends[read];
    si.hStdInput=read ? GetStdHandle(STD_INPUT_HANDLE) : remote;
    si.hStdOutput=read ? remote : GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
    BOOL ok=SetHandleInformation(local,HANDLE_FLAG_INHERIT,0) &&
        CreateProcessW(shell,line,NULL,NULL,TRUE,0,NULL,NULL,&si,&pi);
    if (!ok) msvcrt_set_errno(GetLastError());
    free(line);
    CloseHandle(remote);
    if (!ok) { CloseHandle(local); return NULL; }
    CloseHandle(pi.hThread);
    int fd=_open_osfhandle((intptr_t)local,text ? _O_TEXT : _O_BINARY);
    if (fd<0) {
        CloseHandle(pi.hProcess);
        CloseHandle(local);
        return NULL;
    }
    compact_file *stream=crt_lock_descriptor(fd);
    if (!crt_reserve_stream(stream)) {
        crt_unlock_descriptor(stream);
        _close(fd);
        CloseHandle(pi.hProcess);
        return NULL;
    }
    stream->mode=read ? crt_can_read : crt_can_write;
    stream->descriptor_only=FALSE;
    stream->child=pi.hProcess;
    crt_unlock_descriptor(stream);
    return stream;
}

int CDECL _pclose(compact_file *stream)
{
    if (!MSVCRT_CHECK_PMT(stream)) return -1;
    _lock_file(stream);
    HANDLE process=stream->child;
    stream->child=NULL;
    _unlock_file(stream);
    if (!process) { *_errno()=ECHILD; return -1; }
    fclose(stream);
    DWORD code;
    if (WaitForSingleObject(process,INFINITE)!=WAIT_OBJECT_0 || !GetExitCodeProcess(process,&code)) {
        msvcrt_set_errno(GetLastError());
        code=-1;
    }
    CloseHandle(process);
    return code;
}
