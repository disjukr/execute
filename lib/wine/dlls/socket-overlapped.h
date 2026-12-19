/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Event-based overlapped stream I/O. A caller may discard the WSABUF
 * descriptors immediately. Its data buffers live through completion. */
struct socket_request {
    struct socket_request *next;
    OVERLAPPED *op;
    DWORD flags,count;
    WSABUF buffers[];
};

static NTSTATUS socket_io_status(int error)
{
    switch (error) {
    case 0: return STATUS_SUCCESS;
    case WSA_OPERATION_ABORTED: return STATUS_CANCELLED;
    case WSAENOBUFS: return STATUS_NO_MEMORY;
    case WSAEFAULT: return STATUS_ACCESS_VIOLATION;
    case WSAESHUTDOWN: return STATUS_PIPE_DISCONNECTED;
    case WSAENOTCONN: return STATUS_INVALID_CONNECTION;
    case WSAECONNREFUSED: return STATUS_CONNECTION_REFUSED;
    case WSAECONNRESET: return STATUS_CONNECTION_RESET;
    case WSAECONNABORTED: return STATUS_CONNECTION_ABORTED;
    case WSAETIMEDOUT: return STATUS_IO_TIMEOUT;
    case WSAENETDOWN: return STATUS_NO_SUCH_DEVICE;
    case WSAENETUNREACH: return STATUS_NETWORK_UNREACHABLE;
    case WSAEHOSTUNREACH: return STATUS_HOST_UNREACHABLE;
    default: return STATUS_INVALID_PARAMETER;
    }
}

static void complete_socket_io(struct endpoint *s,OVERLAPPED *op,int error,DWORD bytes,DWORD flags)
{
    HANDLE event=overlapped_event(s->socket,op);
    op->InternalHigh=bytes;
    op->Offset=flags;
    __atomic_store_n(&op->Internal,(ULONG_PTR)socket_io_status(error),__ATOMIC_RELEASE);
    SetEvent(event);
}

/* Reuse the synchronous transfer path, including scatter/gather and EOF.
 * socket_cs is recursive. No call can drop the outer lock or block here. */
static int try_socket_io(struct endpoint *s,BOOL send,WSABUF *buffers,DWORD count,DWORD *done,DWORD *flags)
{
    BOOL saved=s->nonblocking;
    s->nonblocking=TRUE;
    int result=send ? WS2_sendto(s->socket,buffers,count,done,*flags,NULL,0,NULL,NULL)
                    : WS2_recv_base(s->socket,buffers,count,done,flags,NULL,NULL,NULL,NULL,NULL);
    s->nonblocking=saved;
    return result ? WSAGetLastError() : 0;
}

static void finish_request(struct endpoint *s,unsigned direction,int error,DWORD done,DWORD flags)
{
    struct socket_request *request=s->io[direction];
    s->io[direction]=request->next;
    --s->pending_count;
    complete_socket_io(s,request->op,error,done,flags);
    HeapFree(GetProcessHeap(),0,request);
}

static void cancel_socket_io(struct endpoint *s)
{
    for (unsigned i=0;i<2;i++)
        while (s->io[i]) finish_request(s,i,WSA_OPERATION_ABORTED,0,0);
}

static void service_socket_io(struct endpoint *s)
{
    for (unsigned i=0;i<2;i++) {
        struct socket_request *request;
        while ((request=s->io[i])) {
            if (!ready(s,i) && !(s->host ? host_status(s).error : !s->peer || s->peer->shutdown_read)
                    && !(i ? s->shutdown_write : s->shutdown_read)) break;
            DWORD done=0,flags=request->flags;
            int error=try_socket_io(s,i,request->buffers,request->count,&done,&flags);
            if (error==WSAEWOULDBLOCK) break;
            finish_request(s,i,error,done,i ? 0 : flags);
        }
    }
}

static int submit_socket_io(struct endpoint *s,BOOL send,WSABUF *buffers,DWORD count,
                            DWORD *bytes,DWORD *flags,OVERLAPPED *op)
{
    if (!flags) return finish(WSAEFAULT);
    if (*flags&~(send ? MSG_DONTROUTE : MSG_PEEK)) return finish(WSAEOPNOTSUPP);
    unsigned size;
    int error=buffer_size(buffers,count,&size);
    if (error) return finish(error);
    if (!s->remote.sin_port) return finish(WSAENOTCONN);
    if (!ResetEvent(overlapped_event(s->socket,op))) return finish(WSA_INVALID_HANDLE);
    op->InternalHigh=0;
    op->Internal=STATUS_PENDING;
    if (!s->io[send]) {
        DWORD done=0;
        error=try_socket_io(s,send,buffers,count,&done,flags);
        if (error!=WSAEWOULDBLOCK) {
            if (bytes) *bytes=done;
            if (error) op->Internal=(ULONG_PTR)socket_io_status(error);
            else complete_socket_io(s,op,0,done,send ? 0 : *flags);
            return finish(error);
        }
    }
    struct socket_request *request;
    if (s->pending_count>=256 || !start_monitor() ||
        !(request=HeapAlloc(GetProcessHeap(),0,sizeof(*request)+sizeof(*buffers)*count))) {
        op->Internal=(ULONG_PTR)STATUS_NO_MEMORY;
        return finish(WSAENOBUFS);
    }
    request->op=op;
    request->flags=*flags;
    request->count=count;
    request->next=NULL;
    __builtin_memcpy(request->buffers,buffers,count*sizeof(*buffers));
    struct socket_request **tail=&s->io[send];
    while (*tail) tail=&(*tail)->next;
    *tail=request;
    ++s->pending_count;
    return finish(WSA_IO_PENDING);
}
