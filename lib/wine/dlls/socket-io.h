/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Synchronous transport for Wine's socket wrappers. Only endpoints in the
 * calling process are reachable. The socket lock protects all queue state.
 */
static int buffer_size(const WSABUF *buffers,DWORD count,unsigned *size)
{
    if (!buffers) return WSAEFAULT;
    if (!count || count>65536) return WSAEINVAL;
    unsigned n=0;
    for (unsigned i=0;i<count;i++) {
        if (!buffers[i].buf && buffers[i].len) return WSAEFAULT;
        if (buffers[i].len>INT_MAX-n) return WSAEMSGSIZE;
        n+=buffers[i].len;
    }
    *size=n;
    return 0;
}

/* Bound both data and packet headers, including zero-byte datagrams. */
static unsigned available(const struct endpoint *s)
{
    unsigned capacity=s->receive_buffer;
    if (!capacity) capacity=1;
    if (capacity>4*1024*1024) capacity=4*1024*1024;
    if (s->queued>=capacity || s->packets>=4096) return 0;
    return capacity-s->queued;
}

static int enqueue(struct endpoint *to,const struct sockaddr_in *source,
                   const WSABUF *buffers,unsigned length)
{
    struct message *msg=HeapAlloc(GetProcessHeap(),0,sizeof(*msg)+length);
    if (!msg) return WSAENOBUFS;
    *msg=(struct message){.source=*source,.size=length};
    for (unsigned offset=0;offset<length;++buffers) {
        unsigned n=buffers->len<length-offset ? buffers->len : length-offset;
        if (n) __builtin_memcpy(msg->bytes+offset,buffers->buf,n);
        offset+=n;
    }
    if (to->tail) to->tail->next=msg;
    else to->head=msg;
    to->tail=msg;
    to->queued+=length;
    to->packets++;
    wake_waiters();
    return 0;
}

static int WS2_sendto(SOCKET socket,WSABUF *buffers,DWORD count,DWORD *sent,DWORD flags,
        const struct sockaddr *address,int length,OVERLAPPED *overlapped,
        LPWSAOVERLAPPED_COMPLETION_ROUTINE completion)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (overlapped || completion || (flags&~MSG_DONTROUTE)) return finish(WSAEOPNOTSUPP);
    if (!sent) return finish(WSAEFAULT);
    unsigned size=0;
    int error=buffer_size(buffers,count,&size);
    if (error) return finish(error);
    if (s->shutdown_write) return finish(WSAESHUTDOWN);
    if (s->type==SOCK_DGRAM) {
        if (size>65507) return finish(WSAEMSGSIZE);
        if (address && (error=check_address(address,length))) return finish(error);
        const struct sockaddr_in *dest=address ? (const struct sockaddr_in *)address : &s->remote;
        if (!dest->sin_port) return finish(WSAEDESTADDRREQ);
        if (!loopback(dest->sin_addr.s_addr)) return finish(WSAENETUNREACH);
        if ((error=bind_implicit(s))) return finish(error);
        struct sockaddr_in source=local_address(s);
        struct endpoint *to=destination(SOCK_DGRAM,dest,&source);
        /* UDP does not acknowledge the receiver or its queue space. */
        if (to && !to->shutdown_read && to->packets<4096 && available(to)>=size)
            error=enqueue(to,&source,buffers,size);
    } else {
        if (!s->remote.sin_port) return finish(WSAENOTCONN);
        struct timeout timeout=deadline(s->send_timeout);
        for (;;) {
            if (s->shutdown_write) return finish(WSAESHUTDOWN);
            if (!s->peer || s->peer->shutdown_read) return finish(WSAECONNRESET);
            if (!size) break;
            unsigned room=available(s->peer);
            if (room) {
                if (size>room) size=room;
                error=enqueue(s->peer,&s->local,buffers,size);
                break;
            }
            if ((error=wait_endpoint(s,timeout))) return finish(error);
        }
    }
    if (!error) *sent=size;
    return finish(error);
}

/* Preserve datagram boundaries. A stream read can span multiple writes.
 * PEEK uses a private offset and never changes the queue. */
static int dequeue(struct endpoint *s,WSABUF *buffers,unsigned capacity,DWORD *received,BOOL peek)
{
    unsigned copied=0,used=0;
    BOOL datagram=s->type==SOCK_DGRAM;
    for (struct message *msg=s->head;msg; ) {
        unsigned pos=msg->offset;
        while (pos<msg->size && copied<capacity) {
            if (used==buffers->len) { ++buffers; used=0; continue; }
            unsigned n=buffers->len-used;
            if (n>msg->size-pos) n=msg->size-pos;
            __builtin_memcpy(buffers->buf+used,msg->bytes+pos,n);
            pos+=n;
            used+=n;
            copied+=n;
        }
        struct message *next=msg->next;
        BOOL partial=pos<msg->size;
        if (!peek) {
            s->queued-=pos-msg->offset;
            msg->offset=pos;
            if (!partial || datagram) pop_message(s);
        }
        msg=next;
        if (datagram || copied==capacity) {
            *received=copied;
            if (datagram && partial) return WSAEMSGSIZE;
            return 0;
        }
    }
    *received=copied;
    return 0;
}

static int WS2_recv_base(SOCKET socket,WSABUF *buffers,DWORD count,DWORD *received,DWORD *flags,
        struct sockaddr *address,int *length,OVERLAPPED *overlapped,
        LPWSAOVERLAPPED_COMPLETION_ROUTINE completion,WSABUF *control)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (overlapped || completion || control) return finish(WSAEOPNOTSUPP);
    if (!received || !flags) return finish(WSAEFAULT);
    if (*flags&~MSG_PEEK) return finish(WSAEOPNOTSUPP);
    unsigned capacity=0;
    int error=buffer_size(buffers,count,&capacity);
    if (error) return finish(error);
    if (s->type==SOCK_STREAM && !s->remote.sin_port) return finish(WSAENOTCONN);
    if (!s->local.sin_port) return finish(WSAEINVAL);
    if (address && (!length || *length<(int)sizeof(struct sockaddr_in))) return finish(WSAEFAULT);
    struct timeout timeout=deadline(s->receive_timeout);
    for (;;) {
        if (s->shutdown_read) return finish(WSAESHUTDOWN);
        if (s->reset) return finish(WSAECONNRESET);
        if (s->head) break;
        if (s->type==SOCK_STREAM && (!s->peer || s->peer->shutdown_write)) {
            *received=0;
            *flags=0;
            return finish(0);
        }
        if ((error=wait_endpoint(s,timeout))) return finish(error);
    }
    if (address) write_address(address,length,&s->head->source);
    BOOL peek=!!(*flags&MSG_PEEK);
    *flags=0;
    error=dequeue(s,buffers,capacity,received,peek);
    if (!peek) wake_waiters();
    return finish(error);
}

static BOOL ready(const struct endpoint *s,unsigned set)
{
    switch (set) {
    case 0: /* readable */
        if (s->listening) return !!s->pending;
        return s->head || (s->type==SOCK_STREAM && s->remote.sin_port &&
                           (!s->peer || s->peer->shutdown_write));
    case 1: /* writable, including a completed nonblocking connect */
        if (s->shutdown_write) return FALSE;
        return s->type==SOCK_DGRAM || (s->peer && !s->peer->shutdown_read && available(s->peer));
    default: /* failed nonblocking connect */
        return !!s->error;
    }
}

int WINAPI select(int ignored,fd_set *read_set,fd_set *write_set,fd_set *except_set,
                  const struct timeval *tv)
{
    fd_set *sets[]={read_set,write_set,except_set};
    unsigned serial[3][FD_SETSIZE];
    BOOL first=TRUE;
    EnterCriticalSection(&socket_cs);
    if (!num_startup) return finish(WSANOTINITIALISED);
    if (tv && (tv->tv_sec<0 || (unsigned)tv->tv_usec>=1000000)) return finish(WSAEINVAL);
    if ((!read_set || !read_set->fd_count) && (!write_set || !write_set->fd_count) &&
        (!except_set || !except_set->fd_count)) return finish(WSAEINVAL);
    DWORD ms=tv ? tv->tv_sec>4294966 ? INFINITE-1 :
                    tv->tv_sec*1000u+(tv->tv_usec+999)/1000 : INFINITE;
    struct timeout timeout=deadline(ms==INFINITE ? 0 : ms);
    for (;;) {
        BOOL any=FALSE;
        for (unsigned i=0;i<3;i++) {
            fd_set *set=sets[i];
            if (!set) continue;
            if (set->fd_count>FD_SETSIZE) return finish(WSAEINVAL);
            for (unsigned j=0;j<set->fd_count;j++) {
                struct endpoint *s=lookup(set->fd_array[j]);
                if (!s || (!first && serial[i][j]!=s->serial)) return finish(WSAENOTSOCK);
                serial[i][j]=s->serial;
                if (ready(s,i)) any=TRUE;
            }
        }
        if (any || !ms) break;
        first=FALSE;
        int error=wait_for_change(timeout);
        if (error==WSAETIMEDOUT) ms=0;
        else if (error) return finish(error);
    }
    int n=0;
    for (unsigned i=0;i<3;i++) {
        fd_set *set=sets[i];
        if (!set) continue;
        unsigned count=set->fd_count;
        set->fd_count=0;
        for (unsigned j=0;j<count;j++) {
            SOCKET socket=set->fd_array[j];
            if (ready(lookup(socket),i)) n+=add_fd_to_set(socket,set);
        }
    }
    LeaveCriticalSection(&socket_cs);
    return n;
}
