/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Record socket notifications under socket_cs. The event is only a wakeup:
 * enumeration consumes the record and the relevant socket call rearms it. */
static BOOL monitor_active;

static void record_event(struct endpoint *s,unsigned bit,int error)
{
    LONG mask=1L<<bit;
    if (!(s->armed&mask)) return;
    s->armed&=~mask;
    s->events.lNetworkEvents|=mask;
    s->events.iErrorCode[bit]=error;
    SetEvent(s->event);
}

static void signal_socket(struct endpoint *s)
{
    if (!s->armed) return;
    if (s->listening) {
        if (accept_pending(s)) record_event(s,FD_ACCEPT_BIT,0);
        return;
    }
    struct network_request status={0};
    if (s->host) {
        status=host_status(s);
        if (status.flags&CONNECTING) return;
    }
    if (s->connect_pending) {
        s->connect_pending=FALSE;
        record_event(s,FD_CONNECT_BIT,s->host ? status.error : s->error);
    }
    if (s->type==SOCK_STREAM && !s->remote.sin_port) return;
    if (!s->shutdown_write && (s->host ? (status.flags&WRITABLE) : ready(s,1)))
        record_event(s,FD_WRITE_BIT,0);
    if (s->shutdown_read) return;
    if (s->head || (status.flags&READABLE)) record_event(s,FD_READ_BIT,0);
    else if (s->type==SOCK_STREAM &&
             (s->host ? (status.error || (status.flags&PEER_EOF)) : (!s->peer || s->peer->shutdown_write)))
        record_event(s,FD_CLOSE_BIT,s->reset ? WSAECONNRESET : status.error);
}

/* A single thread sleeps on the same network generation as select(). Take
 * the snapshot before scanning so a provider wakeup cannot get lost. */
static DWORD WINAPI monitor_sockets(void *unused)
{
    EnterCriticalSection(&socket_cs);
    for (;;) {
        struct timeout timeout=deadline(0);
        BOOL active=FALSE;
        for (unsigned i=0;i<socket_list_size;i++) {
            struct endpoint *s=sockets+i;
            if (!s->serial) continue;
            if (s->pending_count) service_socket_io(s);
            if (!s->mask && !s->pending_count) continue;
            active=TRUE;
            signal_socket(s);
        }
        if (!active || wait_for_change(&timeout)) break;
    }
    monitor_active=FALSE;
    LeaveCriticalSection(&socket_cs);
    return 0;
}

static BOOL start_monitor(void)
{
    if (monitor_active) {
        wake_waiters();
        return TRUE;
    }
    HANDLE thread=CreateThread(NULL,0,monitor_sockets,NULL,0,NULL);
    if (!thread) return FALSE;
    monitor_active=TRUE;
    CloseHandle(thread);
    return TRUE;
}

int WINAPI WSAEventSelect(SOCKET socket,WSAEVENT event,LONG mask)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (mask&~(FD_ACCEPT|FD_CONNECT|FD_READ|FD_WRITE|FD_CLOSE)) return finish(WSAEINVAL);
    if (mask && !event) return finish(WSAEINVAL);
    if (mask && !start_monitor()) return finish(WSAENOBUFS);
    s->event=mask ? event : NULL;
    s->events=(WSANETWORKEVENTS){0};
    s->mask=s->armed=mask;
    if (!(mask&FD_CONNECT)) s->connect_pending=FALSE;
    if (mask) {
        s->nonblocking=TRUE;
        signal_socket(s);
    } else if (monitor_active) wake_waiters();
    return finish(0);
}

int WINAPI WSAEnumNetworkEvents(SOCKET socket,WSAEVENT event,WSANETWORKEVENTS *events)
{
    struct endpoint *s=acquire(socket);
    if (!s) return SOCKET_ERROR;
    if (!events) return finish(WSAEFAULT);
    signal_socket(s);
    if (event && !ResetEvent(event)) return finish(WSAEINVAL);
    *events=s->events;
    s->events=(WSANETWORKEVENTS){0};
    return finish(0);
}
