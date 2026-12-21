/* Worker transport for the Wine 11.23 process, thread and wait objects. */
#include "../../process/process-services.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ntstatus.h"
#include "process.h"
#include <thread.h>
#include "request.h"
#include "handle.h"
#include "file.h"
#include <limits.h>
#include "winuser.h"
#include "user.h"
#include "ntuser.h"
#include "winternl.h"
#include "ddk/wdm.h"

#define EXPORT(n) __attribute__((export_name(n)))
#define QUERY PROCESS_QUERY_LIMITED_INFORMATION
#define THREAD_QUERY THREAD_QUERY_LIMITED_INFORMATION
#define RESUME THREAD_SUSPEND_RESUME
static const struct object_ops process_ops, thread_ops, startup_info_ops, event_sync_ops;
/* One object directory in this Execute server/desktop. This only refers to
 * guest named objects and cannot be resolved by the host's object manager. */
static const WCHAR base_directory_type_name[] = {'D','i','r','e','c','t','o','r','y'};
static struct type_descr base_directory_type = {
    {base_directory_type_name,sizeof(base_directory_type_name)}, DIRECTORY_ALL_ACCESS,
    {STANDARD_RIGHTS_READ|DIRECTORY_QUERY|DIRECTORY_TRAVERSE,
     STANDARD_RIGHTS_WRITE|DIRECTORY_CREATE_OBJECT|DIRECTORY_CREATE_SUBDIRECTORY,
     STANDARD_RIGHTS_EXECUTE|DIRECTORY_QUERY|DIRECTORY_TRAVERSE,DIRECTORY_ALL_ACCESS}
};
static const struct object_ops base_directory_ops = {
    .size=sizeof(struct object), .type=&base_directory_type
};
static struct object *base_directory;

/* The share represents an unbound composition endpoint, not a waitable or
 * native host resource. The normal Wine handle table owns all references. */
static const WCHAR composition_name[] = {'C','o','m','p','o','s','i','t','i','o','n'};
static struct type_descr composition_type = {
    {composition_name,sizeof(composition_name)}, STANDARD_RIGHTS_REQUIRED|3,
    {STANDARD_RIGHTS_READ|1,STANDARD_RIGHTS_READ|2,STANDARD_RIGHTS_READ,STANDARD_RIGHTS_REQUIRED|3}
};
struct shared_composition {
    struct object obj;
    unsigned owner_pid, key, hwnd, plane, resource_type;
};
struct type_descr no_type;
static unsigned next_composition_key=1;
struct composition_input_sink {
    struct object obj;
    unsigned hwnd;
};
static const struct object_ops composition_input_ops = {
    .size=sizeof(struct composition_input_sink), .type=&no_type,
};
static const struct object_ops composition_ops = {
    .size=sizeof(struct shared_composition), .type=&composition_type,
    .map_access=default_map_access,
};
struct composition_surface {
    struct object obj;
    struct object *resource;
    unsigned binding, presentation_key;
};
static void destroy_composition_surface(struct object *obj)
{
    struct composition_surface *surface=(struct composition_surface *)obj;
    if (surface->resource) release_object(surface->resource);
}
static const struct object_ops composition_surface_ops = {
    .size=sizeof(struct composition_surface), .type=&composition_type,
    .map_access=default_map_access, .destroy=destroy_composition_surface,
};
/* Each token pins the backings selected at enqueue, even if the producer
 * closes or rebinds a surface before submission. */
struct composition_update {
    struct object *resource;
    unsigned binding,origin;
};
struct composition_token {
    struct object obj;
    struct composition_update *updates;
    unsigned count,capacity,submitted;
};
static void destroy_composition_token(struct object *obj)
{
    struct composition_token *token=(struct composition_token *)obj;
    for (unsigned i=0;i<token->count;i++) release_object(token->updates[i].resource);
    free(token->updates);
}
static const struct object_ops composition_token_ops = {
    .size=sizeof(struct composition_token), .type=&no_type, .destroy=destroy_composition_token,
};
static struct list process_list = LIST_INIT(process_list), thread_list = LIST_INIT(thread_list);
static struct list object_list = LIST_INIT(object_list);
struct thread *current;
unsigned global_error;
static unsigned running_processes, user_processes;
static struct timeout_user *shutdown_timeout;
#define user_shared_data NULL
#define user_shared_data_timeout 0
#define get_keyed_event_obj(...) NULL
#define debug_level 0
#define get_inproc_device_fd() (-1)
#define create_inproc_internal_sync(m,s) NULL
#define native_machine IMAGE_FILE_MACHINE_AMD64
#define get_page_size() 4096
#define get_reply_max_size() 0
#define set_reply_data(...) __builtin_trap()
#define thread_get_impersonation_token(t) NULL
#define resume_delayed_debug_events(t) ((void)0)
#define generate_debug_event(t,k,p) ((void)0)
#define free_kernel_objects(o) ((void)0)
#define unlink_named_object(o) ((void)0)

/* APC arguments are guest values. Only another thread of the issuing
 * process can use its callback address. Wine tests user_apc in check_wait. */
struct guest_apc {
    struct list entry;
    uint64_t routine,args[3];
};
static struct guest_apc *pop_guest_apc(struct thread *thread)
{
    struct list *entry=list_head(&thread->user_apc);
    if (!entry) return NULL;
    list_remove(entry);
    return LIST_ENTRY(entry,struct guest_apc,entry);
}
#define cancel_terminating_thread_asyncs(t) ((void)0)
static void gui_thread_cleanup(struct thread *);
static void cleanup_guest_thread(struct thread *thread)
{
    struct guest_apc *apc;
    while ((apc=pop_guest_apc(thread))) free(apc);
    cleanup_thread_completion(thread);
    gui_thread_cleanup(thread);
}
#define cleanup_thread(t) cleanup_guest_thread(t)
#define kill_console_processes(t,c) ((void)0)
void abandon_mutexes(struct thread *);
static void destroy_guest_mutant(struct object *);
static void destroy_guest_semaphore(struct object *);
static void destroy_guest_event(struct object *);
static void destroy_guest_timer(struct object *);
#define abandon_inproc_mutexes(t) ((void)0)
#define send_thread_signal(t,s) ((void)0)
#define close_process_desktop(p) ((void)0)
#define cancel_terminating_process_asyncs(p) ((void)0)

#define free_mapped_views(p) ((void)0)
#define remove_process_locks(p) ((void)0)
#define finish_process_tracing(p) ((void)0)
static void destroy_guest_job(struct object *);
static void terminate_job_process(struct process *,int);
static void start_sigkill_timer(struct process *p) {
    --running_processes;
    if (!p->is_system) --user_processes;
}
void *mem_alloc(size_t size) {
    void *p = calloc(1,size);
    if (!p) set_error(STATUS_NO_MEMORY);
    return p;
}

static void process_killed(struct process *);
__attribute__((import_module("transport"),import_name("wake")))
extern void transport_wake(unsigned tid, unsigned status);
static int send_thread_wakeup(struct thread *t, client_ptr_t cookie, int status) {
    if (cookie) transport_wake(t->id,status);
    return 0;
}
struct comp_msg;
struct completion;
static void dispose_completion_message(struct comp_msg *);
static void mark_completion_dequeued(struct comp_msg *);
static void cancel_port_wait_packets(struct completion *);
static void notify_wait_packets(struct object *);
static void complete_warp_batches(struct object *);
struct guest_process {
    struct process process;
    struct guest_process *next_job_exit;
    unsigned job_exit_code;
    uint64_t retired_user_time, retired_cycles;
    uint64_t working_min, working_max;
    uint64_t warp_resource_owner;
    unsigned warp_serial, dpi_context;
    unsigned power_throttling;
    struct event *commit_events[COMPOSITION_CHANNEL_LIMIT];
};
static void init_guest_process(struct guest_process *p)
{
    p->next_job_exit=NULL;
    p->retired_user_time=p->retired_cycles=0;
    p->dpi_context=0;
    p->power_throttling=0;
    /* Default soft bounds for a newly created Windows desktop process. */
    p->working_min=50*get_page_size();
    p->working_max=345*get_page_size();
}

static unsigned result[16];
static obj_handle_t *inherited_handles;
static unsigned inherited_capacity;
EXPORT("inheritBuffer") void *inherit_buffer(unsigned count)
{
    if (count>UINT_MAX/sizeof(*inherited_handles)) return NULL;
    if (count>inherited_capacity) {
        obj_handle_t *buffer=realloc(inherited_handles,count*sizeof(*buffer));
        if (!buffer) return NULL;
        inherited_handles=buffer;
        inherited_capacity=count;
    }
    return inherited_handles;
}
static obj_handle_t active_handles[1024];
EXPORT("activeHandles") const obj_handle_t *active_handle_buffer(void) { return active_handles; }
#include "wine-server.inc"

#include "warp-batch.h"
static const struct object_ops process_ops = {.size=sizeof(struct guest_process), .type=&process_type, .get_sync=process_get_sync, .destroy=destroy_guest_process};
static const struct object_ops thread_ops = {.size=sizeof(struct thread), .type=&thread_type, .get_sync=thread_get_sync, .destroy=thread_destroy};
static const struct object_ops startup_info_ops = {.size=sizeof(struct startup_info), .type=&no_type, .get_sync=startup_info_get_sync, .destroy=startup_info_destroy};
static struct guest_object_type queried_type;
EXPORT("objectType") const struct guest_object_type *object_type_buffer(void) { return &queried_type; }
static unsigned create_composition_share(struct process *process,unsigned hwnd,unsigned plane,
                                         unsigned type,unsigned *key,unsigned *out)
{
    if (!*key && !next_composition_key) return STATUS_INTEGER_OVERFLOW;
    struct shared_composition *share=alloc_object(&composition_ops);
    if (!share) return get_error();
    share->key=*key ? *key : next_composition_key++;
    share->owner_pid=process->id;
    share->hwnd=hwnd;
    share->plane=plane;
    share->resource_type=type;
    *out=alloc_handle_no_access_check(process,share,1,0);
    if (*out) *key=share->key;
    release_object(share);
    return get_error();
}
#include "gui.c"
EXPORT("result") unsigned *get_result(void) { return result; }
#include "process-snapshot.h"
#include "wait-packet.h"
#include "warp-resource.h"

static WCHAR process_image_name_buffer[32767];
EXPORT("processImageNameBuffer") WCHAR *get_process_image_name_buffer(void)
{
    return process_image_name_buffer;
}

EXPORT("queryProcessImageName") unsigned query_process_image_name(unsigned tid,unsigned handle,unsigned capacity)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if ((capacity&1) || capacity>sizeof(process_image_name_buffer)) return STATUS_INVALID_PARAMETER;
    clear_error();
    struct process *process=get_process_from_handle(handle,PROCESS_QUERY_LIMITED_INFORMATION);
    if (!process) return get_error();
    result[0]=process->imagelen;
    unsigned count=process->imagelen < capacity ? process->imagelen : capacity;
    if (count) memcpy(process_image_name_buffer,process->image,count);
    unsigned status=process->image ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
    release_object(process);
    return status;
}

/* One live host Worker holds one reference to its initial thread. */
static int job_full(struct job *,struct process *);
EXPORT("create") unsigned create(unsigned parent_tid,unsigned machine,unsigned image_length,
                                 unsigned inherit,unsigned count,unsigned breakaway,unsigned requested_job,
                                 unsigned subsystem)
{
    if (count>inherited_capacity || (count && !inherit)) return STATUS_INVALID_PARAMETER;
    if (!machine) machine=native_machine;
    if (machine!=native_machine && machine!=IMAGE_FILE_MACHINE_I386) return STATUS_INVALID_PARAMETER;
    if ((image_length&1) || image_length>sizeof(process_image_name_buffer)) return STATUS_INVALID_PARAMETER;
    current = parent_tid ? get_ptid_entry(parent_tid) : NULL;
    if (parent_tid && !current) return STATUS_INVALID_CID;
    if (!current && requested_job) return STATUS_INVALID_HANDLE;
    clear_error();
    WCHAR *image=image_length ? mem_alloc(image_length) : NULL;
    if (image_length && !image) return get_error();
    if (image) memcpy(image,process_image_name_buffer,image_length);
    if (current) {
        struct job *job=current->process->job;
        if (job && (job->limit_flags&JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)) job=NULL;
        if (job && breakaway) {
            if (!(job->limit_flags&JOB_OBJECT_LIMIT_BREAKAWAY_OK)) { free(image); return STATUS_ACCESS_DENIED; }
            job=NULL;
        }
        if (requested_job) {
            struct job *requested=get_job_obj(current->process,requested_job,JOB_OBJECT_ASSIGN_PROCESS);
            if (!requested) { free(image); return get_error(); }
            /* The parent's handle pins this object throughout create().
             * Don't let a job list replace a mandatory inherited job. */
            release_object(requested);
            if (job && job!=requested) { free(image); return STATUS_NOT_SUPPORTED; }
            job=requested;
        }
        if (job && job_full(job,NULL)) { free(image); return STATUS_QUOTA_EXCEEDED; }
        struct new_process_request request = {
            .flags=inherit ? PROCESS_CREATE_FLAGS_INHERIT_HANDLES : 0,
            .handles_size=count*sizeof(*inherited_handles),
            .machine=machine,.access=SYNCHRONIZE|QUERY|PROCESS_VM_READ|PROCESS_VM_WRITE|PROCESS_VM_OPERATION|
                PROCESS_QUERY_INFORMATION|PROCESS_SET_INFORMATION|PROCESS_SET_QUOTA|PROCESS_TERMINATE|
                PROCESS_DUP_HANDLE|PROCESS_SUSPEND_RESUME
        };
        struct new_process_reply child = {0};
        req_new_process(&request,&child);
        struct new_thread_reply initial = {0};
        if (!get_error())
            req_new_thread(&(struct new_thread_request){.process=child.handle,
                .access=SYNCHRONIZE|THREAD_QUERY|RESUME|THREAD_SET_THREAD_TOKEN,
                .flags=THREAD_CREATE_FLAGS_CREATE_SUSPENDED},&initial);
        if (get_error()) {
            unsigned status = get_error();
            free(image);
            if (child.pid) {
                struct process *p = get_ptid_entry(child.pid);
                if (p) set_process_startup_state(p,STARTUP_ABORTED);
            }
            if (child.info) close_handle(current->process,child.info);
            if (child.handle) close_handle(current->process,child.handle);
            return status;
        }
        struct process *p=get_ptid_entry(child.pid);
        if (job) add_job_process(job,p);
        p->image_info.subsystem=subsystem;
        p->image=image;
        p->imagelen=image_length;
        result[0]=child.handle; result[1]=initial.handle; result[2]=child.pid; result[3]=initial.tid; result[4]=child.info;
        return 0;
    }

    /* A root Worker has no Windows parent to issue a creation request. */
    struct process *p = create_process(-1,NULL,0,NULL,NULL,NULL,0,NULL);
    if (!p) {
        free(image);
        return get_error();
    }
    p->image=image;
    p->imagelen=image_length;
    p->machine=machine;
    p->image_info.subsystem=subsystem;
    struct thread *t = create_thread(-1,p,NULL);
    if (t) {
        add_process_thread(p,t);
        result[0]=result[1]=result[4]=0;
        result[2]=p->id;
        result[3]=t->id;
    }
    release_object(p);
    return t ? 0 : STATUS_NO_MEMORY;
}
/* With no handles, WAIT_ALL is the initial suspended-thread gate. */
static unsigned worker_wait_ex(unsigned handle, unsigned count, unsigned ms, unsigned flags)
{
    union select_op op = {.wait={.op=SELECT_WAIT_ALL,.handles={handle}}};
    abstime_t deadline = ms == INFINITE ? TIMEOUT_INFINITE : timeout_to_abstime(-(timeout_t)ms * 10000);
    select_on(&op,offsetof(union select_op,wait.handles) + count*sizeof(obj_handle_t),1,flags,deadline);
    return get_error();
}

static unsigned worker_wait(unsigned handle, unsigned count, unsigned ms)
{
    return worker_wait_ex(handle,count,ms,0);
}

/* The broker copies each response before servicing another guest request. */
struct guest_completion_entry { uint64_t key,value; uint32_t status,pad; uint64_t information; };
static struct guest_completion_entry completion_entries[64];

EXPORT("completionEntries") void *get_completion_entries(void) { return completion_entries; }

EXPORT("queueUserApc") unsigned queue_user_apc(unsigned tid,unsigned handle,uint64_t routine,
                                                uint64_t arg1,uint64_t arg2,uint64_t arg3)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct thread *thread=get_thread_from_handle(handle,THREAD_SET_CONTEXT);
    if (!thread) return get_error();
    if (thread->process!=current->process) set_error(STATUS_NOT_SUPPORTED);
    else if (thread->state!=RUNNING) set_error(STATUS_THREAD_IS_TERMINATING);
    else {
        struct guest_apc *apc=mem_alloc(sizeof(*apc));
        if (apc) {
            apc->routine=routine;
            apc->args[0]=arg1;
            apc->args[1]=arg2;
            apc->args[2]=arg3;
            list_add_tail(&thread->user_apc,&apc->entry);
            wake_thread(thread);
        }
    }
    release_object(thread);
    return get_error();
}

EXPORT("takeUserApc") const uint64_t *take_user_apc(unsigned tid)
{
    static uint64_t reply[4];
    struct thread *thread=get_ptid_entry(tid);
    if (!thread || thread->obj.ops!=&thread_ops) return NULL;
    struct guest_apc *apc=pop_guest_apc(thread);
    if (!apc) return NULL;
    reply[0]=apc->routine;
    memcpy(reply+1,apc->args,sizeof(apc->args));
    free(apc);
    return reply;
}

EXPORT("createIoObject") unsigned create_io_object(unsigned tid,unsigned reserve,unsigned access,
                                                   unsigned attrs,unsigned threads)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    const struct object_ops *ops=reserve ? &completion_reserve_ops : &completion_ops;
    if (reserve) access=ops->type->valid_access;
    const unsigned generic=GENERIC_READ|GENERIC_WRITE|GENERIC_EXECUTE|GENERIC_ALL|MAXIMUM_ALLOWED;
    if (access&~(ops->type->valid_access|generic)) return STATUS_ACCESS_DENIED;
    struct object *object=alloc_object(ops);
    if (!object) return get_error();
    const struct reserve_init_data reservation={.type=MemoryReserveObjectTypeIoCompletion};
    const struct completion_init_data completion={.concurrent=threads};
    result[0]=0;
    if (ops->init(object,reserve ? (const void *)&reservation : (const void *)&completion))
        result[0]=alloc_handle_no_access_check(current->process,object,access,attrs);
    release_object(object);
    return get_error();
}

/* Keep a reference on the file object, independent of any particular
 * process handle or issuing thread. Only the broker sees this reference. */
EXPORT("retainIoPort") struct completion *retain_io_port(unsigned tid,unsigned handle)
{
    current=get_ptid_entry(tid);
    if (!current) return NULL;
    clear_error();
    return get_completion_obj(current->process,handle,IO_COMPLETION_MODIFY_STATE);
}

EXPORT("completePipeIo") void complete_pipe_io(struct completion *port,uint64_t key,uint64_t value,
                                              unsigned status,uint64_t bytes)
{
    add_completion(port,key,value,status,bytes);
}

EXPORT("releaseIoPort") void release_io_port(struct completion *port)
{
    release_object(port);
}

EXPORT("postIoCompletion") unsigned post_io_completion(unsigned tid,unsigned handle,unsigned reserve,
                                                       uint64_t key,uint64_t value,unsigned status,uint64_t info)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    req_add_completion(&(struct add_completion_request){.handle=handle,.reserve_handle=reserve,.ckey=key,
        .cvalue=value,.status=status,.information=info},NULL);
    return get_error();
}

EXPORT("takeIoCompletion") unsigned take_io_completion(unsigned tid,unsigned handle,unsigned count,unsigned alertable)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if (!count || count>sizeof(completion_entries)/sizeof(completion_entries[0])) return STATUS_INVALID_PARAMETER;
    clear_error();
    unsigned i=0;
    struct remove_completion_reply reply={0};
    for (;i<count;++i) {
        req_remove_completion(&(struct remove_completion_request){.handle=handle,.alertable=alertable},&reply);
        if (get_error()) break;
        completion_entries[i]=(struct guest_completion_entry){reply.ckey,reply.cvalue,reply.status,0,reply.information};
    }
    result[0]=i;
    result[1]=reply.wait_handle;
    return i ? STATUS_SUCCESS : get_error();
}

EXPORT("waitIoCompletion") unsigned wait_io_completion(unsigned tid,unsigned handle,timeout_t timeout,unsigned alertable)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    union select_op op={.wait={.op=SELECT_WAIT_ALL,.handles={handle}}};
    const abstime_t deadline=timeout==TIMEOUT_INFINITE ? TIMEOUT_INFINITE : timeout_to_abstime(timeout);
    select_on(&op,offsetof(union select_op,wait.handles)+sizeof(obj_handle_t),1,alertable ? SELECT_ALERTABLE : 0,deadline);
    return get_error();
}

EXPORT("takeThreadIoCompletion") unsigned take_thread_io_completion(unsigned tid)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct get_thread_completion_reply reply={0};
    req_get_thread_completion(NULL,&reply);
    if (!get_error()) completion_entries[0]=(struct guest_completion_entry){
        reply.ckey,reply.cvalue,reply.status,0,reply.information};
    return get_error();
}

EXPORT("waitPair") unsigned wait_pair(unsigned tid, unsigned changed, unsigned object,
                                      timeout_t timeout)
{
    current = get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    if (object) {
        struct object *target=get_handle_obj(current->process,object,SYNCHRONIZE,NULL);
        if (!target) return get_error();
        const int mutex=target->ops==&mutex_ops;
        release_object(target);
        if (mutex) return STATUS_INVALID_PARAMETER_3;
    }
    union select_op op = {.wait={.op=SELECT_WAIT,.handles={changed,object}}};
    unsigned count = object ? 2 : 1;
    abstime_t deadline = timeout == TIMEOUT_INFINITE ? TIMEOUT_INFINITE : timeout_to_abstime(timeout);
    select_on(&op,offsetof(union select_op,wait.handles) + count*sizeof(obj_handle_t),1,0,deadline);
    return get_error();
}

static obj_handle_t multiple_wait_handles[MAXIMUM_WAIT_OBJECTS];
EXPORT("multipleWaitHandles") obj_handle_t *get_multiple_wait_handles(void) { return multiple_wait_handles; }

EXPORT("waitMultiple") unsigned wait_multiple(unsigned tid,unsigned count,unsigned mode,
                                             unsigned alertable,timeout_t timeout)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if (!count || count>MAXIMUM_WAIT_OBJECTS) return STATUS_INVALID_PARAMETER_1;
    if (mode>NATIVE_WAIT_SIGNAL_AND_WAIT ||
        (mode==NATIVE_WAIT_SIGNAL_AND_WAIT && count!=2)) return STATUS_INVALID_PARAMETER;
    clear_error();
    union select_op op;
    data_size_t size;
    if (mode==NATIVE_WAIT_SIGNAL_AND_WAIT) {
        if (!multiple_wait_handles[0]) return STATUS_INVALID_HANDLE;
        op.signal_and_wait.op=SELECT_SIGNAL_AND_WAIT;
        op.signal_and_wait.signal=multiple_wait_handles[0];
        op.signal_and_wait.wait=multiple_wait_handles[1];
        size=sizeof(op.signal_and_wait);
    } else {
        op.wait.op=mode==NATIVE_WAIT_ALL ? SELECT_WAIT_ALL : SELECT_WAIT;
        memcpy(op.wait.handles,multiple_wait_handles,count*sizeof(obj_handle_t));
        size=offsetof(union select_op,wait.handles)+count*sizeof(obj_handle_t);
    }
    const abstime_t deadline=timeout==TIMEOUT_INFINITE ? TIMEOUT_INFINITE : timeout_to_abstime(timeout);
    select_on(&op,size,1,SELECT_INTERRUPTIBLE|(alertable ? SELECT_ALERTABLE : 0),deadline);
    return get_error();
}
EXPORT("waitStartup") unsigned wait_startup(unsigned parent, unsigned handle)
{
    current = get_ptid_entry(parent);
    return worker_wait(handle,1,INFINITE);
}
EXPORT("collectStartup") unsigned collect_startup(unsigned parent, unsigned handle, unsigned ph, unsigned th)
{
    current = get_ptid_entry(parent);
    struct get_new_process_info_request request = {.info=handle};
    struct get_new_process_info_reply reply = {0};
    req_get_new_process_info(&request, &reply);
    close_handle(current->process,handle);
    if (reply.success) return 0;
    close_handle(current->process,ph);
    close_handle(current->process,th);
    return reply.exit_code ? reply.exit_code : 0xc00000e5;
}
EXPORT("ready") unsigned ready(unsigned tid)
{
    current = get_ptid_entry(tid);
    set_process_startup_state(current->process,STARTUP_DONE);
    return worker_wait(0,0,INFINITE);
}
EXPORT("pollTimeouts") int poll_timeouts(timeout_t utc, timeout_t monotonic)
{
    current_time = utc;
    monotonic_time = monotonic;
    return get_next_timeout(NULL);
}
EXPORT("finishProcess") void finish_process(unsigned pid, unsigned status)
{
    struct process *p = get_ptid_entry(pid);
    terminate_process(p,NULL,(int)status);
}
static int last_thread(void)
{
    struct get_thread_info_reply reply = {0};
    req_get_thread_info(&(struct get_thread_info_request){.handle=~1u}, &reply);
    return !!(reply.flags & GET_THREAD_INFO_FLAG_LAST);
}
EXPORT("liveThread") int live_thread(unsigned pid, unsigned tid)
{
    struct thread *thread = get_ptid_entry(tid);
    return thread && thread->obj.ops == &thread_ops && thread->process->id == pid && thread->state == RUNNING;
}
EXPORT("threadSuspended") int thread_suspended(unsigned pid,unsigned tid)
{
    if (!live_thread(pid,tid)) return 0;
    return !!is_thread_suspended((struct thread *)get_ptid_entry(tid));
}

EXPORT("accountThreadTime") void account_thread_time(unsigned tid, unsigned low, unsigned high,
                                                   unsigned cycles_low, unsigned cycles_high)
{
    struct thread *thread=get_ptid_entry(tid);
    if (thread && thread->obj.ops==&thread_ops) {
        uint64_t time=((uint64_t)high << 32) | low;
        uint64_t cycles=((uint64_t)cycles_high << 32) | cycles_low;
        struct guest_process *owner=(struct guest_process *)thread->process;
        owner->retired_user_time+=time-thread->guest_user_time;
        owner->retired_cycles+=cycles-thread->guest_cycles;
        thread->guest_user_time=time;
        thread->guest_cycles=cycles;
    }
}

static WCHAR thread_description_buffer[32767];
EXPORT("threadDescriptionBuffer") WCHAR *get_thread_description_buffer(void)
{
    return thread_description_buffer;
}

EXPORT("threadDescription") unsigned thread_description(unsigned tid, unsigned handle, unsigned set, unsigned size)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if ((size & 1) || size>sizeof(thread_description_buffer)) return STATUS_INVALID_PARAMETER;
    clear_error();
    struct thread *thread=get_thread_from_handle(handle,set ? THREAD_SET_LIMITED_INFORMATION :
                                                              THREAD_QUERY_LIMITED_INFORMATION);
    if (!thread) return get_error();
    if (set) {
        WCHAR *description=size ? mem_alloc(size) : NULL;
        if (!size || description) {
            if (size) memcpy(description,thread_description_buffer,size);
            free(thread->desc);
            thread->desc=description;
            thread->desc_len=size;
        }
    } else if (thread->desc_len) {
        memcpy(thread_description_buffer,thread->desc,thread->desc_len);
    }
    result[0]=thread->desc_len;
    release_object(thread);
    return get_error();
}

EXPORT("retainRegistryEvent") unsigned retain_registry_event(unsigned tid,unsigned handle)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct event *event=get_event_obj(current->process,handle,EVENT_MODIFY_STATE);
    if (!event) return get_error();
    result[0]=alloc_handle_no_access_check(current->process,event,EVENT_MODIFY_STATE,0);
    release_object(event);
    return get_error();
}

EXPORT("completeRegistryEvent") void complete_registry_event(unsigned pid,unsigned handle,unsigned signal)
{
    struct process *process=get_process_from_id(pid);
    if (!process) return;
    struct event *event=get_event_obj(process,handle,EVENT_MODIFY_STATE);
    if (event) {
        if (signal) set_event(event);
        close_handle(process,handle);
        release_object(event);
    }
    release_object(process);
}

EXPORT("setDirectoryWatchEvent") unsigned set_directory_watch_event(unsigned pid,unsigned handle,unsigned signal)
{
    struct process *process=get_process_from_id(pid);
    if (!process) return STATUS_INVALID_CID;
    clear_error();
    struct event *event=get_event_obj(process,handle,EVENT_MODIFY_STATE);
    if (event) {
        if (signal) set_event(event);
        else reset_event(event);
        release_object(event);
    }
    release_object(process);
    return get_error();
}
/* Named mutexes live in the guest server only. Directory names are weak
 * references: keeping a name does not keep the object past its last handle. */
struct guest_sync_name {
    struct guest_sync_name *next;
    struct object *object;
    unsigned chars;
    WCHAR value[];
};
static struct guest_sync_name *guest_sync_names;
static WCHAR guest_mutant_buffer[32767];
EXPORT("mutantNameBuffer") WCHAR *mutant_name_buffer(void) { return guest_mutant_buffer; }

EXPORT("querySyncName") unsigned query_sync_name(unsigned tid,unsigned handle)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_PARAMETER;
    clear_error();
    struct object *obj=get_handle_obj(current->process,handle,0,NULL);
    if (!obj) return get_error();
    unsigned status=STATUS_SUCCESS;
    result[0]=0;
    if (obj->ops!=&event_ops && obj->ops!=&mutex_ops && obj->ops!=&semaphore_ops && obj->ops!=&timer_ops)
        status=STATUS_NOT_SUPPORTED;
    else for (struct guest_sync_name *entry=guest_sync_names;entry;entry=entry->next) {
        if (entry->object!=obj) continue;
        result[0]=entry->chars;
        memcpy(guest_mutant_buffer,entry->value,entry->chars*sizeof(WCHAR));
        break;
    }
    release_object(obj);
    return status;
}

static void forget_guest_sync_name(struct object *object)
{
    struct guest_sync_name **slot=&guest_sync_names;
    while (*slot && (*slot)->object!=object) slot=&(*slot)->next;
    if (*slot) {
        struct guest_sync_name *named=*slot;
        *slot=named->next;
        free(named);
    }
}

static void destroy_guest_mutant(struct object *object)
{
    forget_guest_sync_name(object);
    mutex_destroy(object);
}

static void destroy_guest_semaphore(struct object *object)
{
    forget_guest_sync_name(object);
    semaphore_destroy(object);
}

static void destroy_guest_event(struct object *object)
{
    forget_guest_sync_name(object);
    event_destroy(object);
}

static void destroy_guest_timer(struct object *object)
{
    forget_guest_sync_name(object);
    timer_destroy(object);
}

static void destroy_guest_job(struct object *object)
{
    forget_guest_sync_name(object);
    job_destroy(object);
}

static int mutant_name_equal(const WCHAR *a,const WCHAR *b,unsigned chars,int insensitive)
{
    for (unsigned i=0;i<chars;++i) {
        unsigned left=a[i],right=b[i];
        if (insensitive) {
            if (left>='A' && left<='Z') left+='a'-'A';
            if (right>='A' && right<='Z') right+='a'-'A';
        }
        if (left!=right) return 0;
    }
    return 1;
}
#include "alpc-port.h"
#include "power-request.h"
static unsigned create_guest_sync(unsigned tid, unsigned root, unsigned access, unsigned attrs,
                                  unsigned initial, unsigned max, unsigned chars,
                                  const struct object_ops *ops)
{
    current=get_ptid_entry(tid);
    if (!current || attrs&~0xc2u || chars>sizeof(guest_mutant_buffer)/sizeof(WCHAR))
        return STATUS_INVALID_PARAMETER;
    if (access & ~ops->type->valid_access) return STATUS_ACCESS_DENIED;
    clear_error();
    WCHAR *name=guest_mutant_buffer;
    struct guest_sync_name *entry=NULL;
    struct object *mutex=NULL;
    if (chars) {
        struct object *directory=get_handle_obj(current->process,root,DIRECTORY_CREATE_OBJECT,&base_directory_ops);
        if (!directory) return get_error();
        release_object(directory);
        static const WCHAR local[]={'L','o','c','a','l','\\'};
        if (chars>=6 && mutant_name_equal(name,local,6,attrs&0x40)) {name+=6; chars-=6;}
        if (!chars) return STATUS_OBJECT_NAME_INVALID;
        for (unsigned i=0;i<chars;++i)
            if (!name[i] || name[i]=='\\' || name[i]=='/') return STATUS_OBJECT_NAME_INVALID;
        for (entry=guest_sync_names; entry; entry=entry->next) {
            if (entry->chars!=chars) continue;
            /* The loader uses exact case unless OBJ_CASE_INSENSITIVE is requested. */
            if (mutant_name_equal(entry->value,name,chars,attrs&0x40)) {
                if (!(attrs&0x80)) return STATUS_OBJECT_NAME_COLLISION;
                if (entry->object->ops!=ops) return STATUS_OBJECT_TYPE_MISMATCH;
                result[0]=alloc_handle_no_access_check(current->process,entry->object,access,attrs&2);
                return result[0] ? STATUS_OBJECT_NAME_EXISTS : get_error();
            }
        }
        entry=malloc(sizeof(*entry)+chars*sizeof(WCHAR));
        if (!entry) return STATUS_NO_MEMORY;
        entry->chars=chars;
        memcpy(entry->value,name,chars*sizeof(WCHAR));
    } else if (root) return STATUS_INVALID_PARAMETER;
    mutex=alloc_object(ops);
    result[0]=0;
    if (mutex) {
        /* Add the name only once a valid handle was allocated. */
        const struct mutex_init_data m={.owned=0};
        const struct semaphore_init_data sem={.initial=initial,.max=max};
        const struct event_init_data evt={.manual_reset=initial,.initial_state=max};
        const struct timer_init_data timer={.manual=initial};
        const void *data=ops==&mutex_ops ? (const void *)&m :
                         ops==&event_ops ? (const void *)&evt :
                         ops==&timer_ops ? (const void *)&timer : (const void *)&sem;
        if (ops->init(mutex,ops==&job_ops ? NULL : data))
            result[0]=alloc_handle_no_access_check(current->process,mutex,access,attrs&2);
        if (result[0]) {
            if (ops==&mutex_ops && initial) do_grab((struct mutex_sync *)((struct mutex *)mutex)->sync,current);
            if (entry) {
                entry->object=mutex;
                entry->next=guest_sync_names;
                guest_sync_names=entry;
                entry=NULL;
            }
        }
        release_object(mutex);
    }
    free(entry);
    return get_error();
}
EXPORT("createMutant") unsigned create_mutant(unsigned tid,unsigned root,unsigned access,
                                            unsigned attrs,unsigned owned,unsigned chars)
{
    return create_guest_sync(tid,root,access,attrs,!!owned,0,chars,&mutex_ops);
}

EXPORT("createSemaphore") unsigned create_guest_semaphore(unsigned tid,unsigned root,unsigned access,
                                                         unsigned attrs,unsigned initial,unsigned max,unsigned chars)
{
    if (!max || max>INT_MAX || initial>max) return STATUS_INVALID_PARAMETER;
    return create_guest_sync(tid,root,access,attrs,initial,max,chars,&semaphore_ops);
}
static unsigned open_guest_sync(unsigned tid,unsigned root,unsigned access,unsigned attrs,
                                unsigned chars,const struct object_ops *ops)
{
    current=get_ptid_entry(tid);
    if (!current || !chars || chars>sizeof(guest_mutant_buffer)/sizeof(WCHAR) || (attrs&~0x42u))
        return STATUS_INVALID_PARAMETER;
    if (access&~ops->type->valid_access) return STATUS_ACCESS_DENIED;
    clear_error();
    struct object *directory=get_handle_obj(current->process,root,DIRECTORY_TRAVERSE,&base_directory_ops);
    if (!directory) return get_error();
    release_object(directory);
    const WCHAR *name=guest_mutant_buffer;
    static const WCHAR local[]={'L','o','c','a','l','\\'};
    if (chars>=6 && mutant_name_equal(name,local,6,attrs&0x40)) {name+=6; chars-=6;}
    if (!chars) return STATUS_OBJECT_NAME_INVALID;
    for (unsigned i=0;i<chars;++i)
        if (!name[i] || name[i]=='\\' || name[i]=='/') return STATUS_OBJECT_NAME_INVALID;
    for (struct guest_sync_name *entry=guest_sync_names;entry;entry=entry->next) {
        if (entry->chars!=chars || !mutant_name_equal(entry->value,name,chars,attrs&0x40)) continue;
        if (entry->object->ops!=ops) return STATUS_OBJECT_TYPE_MISMATCH;
        result[0]=alloc_handle_no_access_check(current->process,entry->object,access,attrs&2);
        return get_error();
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

EXPORT("openMutant") unsigned open_guest_mutant(unsigned tid,unsigned root,unsigned access,
                                              unsigned attrs,unsigned chars)
{
    return open_guest_sync(tid,root,access,attrs,chars,&mutex_ops);
}

EXPORT("openSemaphore") unsigned open_guest_semaphore(unsigned tid,unsigned root,
                                                      unsigned access,unsigned attrs,unsigned chars)
{
    return open_guest_sync(tid,root,access,attrs,chars,&semaphore_ops);
}

#include "job.h"

/* Only guest handles from a process opened for duplication can be used
 * here. Changing the access mask must never grant new rights. */
EXPORT("duplicateObject") unsigned duplicate_guest_object(unsigned tid,unsigned from,unsigned handle,
                                                          unsigned to,unsigned access,unsigned attrs,unsigned flags)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if ((attrs&~OBJ_INHERIT) || (flags&~(DUPLICATE_SAME_ACCESS|DUPLICATE_CLOSE_SOURCE)))
        return STATUS_INVALID_PARAMETER;
    clear_error();
    result[0]=0;
    struct process *source=get_process_from_handle(from,PROCESS_DUP_HANDLE);
    if (!source) return get_error();
    struct process *target=get_process_from_handle(to,PROCESS_DUP_HANDLE);
    if (target)
    {
        struct handle_entry *entry=get_handle(source,handle);
        if (!entry) set_error(STATUS_INVALID_HANDLE);
        else
        {
            unsigned granted=entry->access&~RESERVED_ALL;
            if ((flags&DUPLICATE_SAME_ACCESS) || access==MAXIMUM_ALLOWED) access=granted;
            else {
                access=map_obj_access(entry->ptr,access);
                /* A shared IPC wait set can contain both events and
                 * mutexes. Only retain defined mutex-specific rights. */
                if (entry->ptr->ops==&mutex_ops)
                    access&=0xffff0000u|mutex_type.valid_access;
            }
            if (access&~granted) set_error(STATUS_ACCESS_DENIED);
            else result[0]=alloc_handle_entry(target,entry->ptr,access,attrs);
        }
        release_object(target);
    }
    unsigned status=get_error();
    if (flags&DUPLICATE_CLOSE_SOURCE) close_handle(source,handle);
    release_object(source);
    return status;
}

EXPORT("createNamedEvent") unsigned create_guest_event(unsigned tid,unsigned root,unsigned access,
                                                        unsigned attrs,unsigned manual,unsigned state,unsigned chars)
{
    if (!chars) return STATUS_OBJECT_NAME_INVALID;
    return create_guest_sync(tid,root,access,attrs,!!manual,!!state,chars,&event_ops);
}

EXPORT("openEvent") unsigned open_guest_event(unsigned tid,unsigned root,unsigned access,
                                              unsigned attrs,unsigned chars)
{
    return open_guest_sync(tid,root,access,attrs,chars,&event_ops);
}

EXPORT("createWaitableTimer") unsigned create_waitable_timer(unsigned tid,unsigned access,unsigned inherit,
                                                             unsigned manual,unsigned chars)
{
    unsigned root=0;
    if (chars) {
        current=get_ptid_entry(tid);
        if (!current) return STATUS_INVALID_CID;
        clear_error();
        if (!base_directory && !(base_directory=alloc_object(&base_directory_ops))) return get_error();
        root=alloc_handle_no_access_check(current->process,base_directory,DIRECTORY_CREATE_OBJECT,0);
        if (!root) return get_error();
    }
    const struct generic_map *mapping=&timer_type.mapping;
    access=access&MAXIMUM_ALLOWED ? TIMER_ALL_ACCESS : map_access(access,mapping);
    unsigned status=create_guest_sync(tid,root,access,OBJ_OPENIF|(inherit ? OBJ_INHERIT : 0),manual,0,chars,&timer_ops);
    if (root) close_handle(current->process,root);
    return status;
}

EXPORT("changeWaitableTimer") unsigned change_waitable_timer(unsigned tid,unsigned handle,
                                                             unsigned cancel,int64_t expire,unsigned period)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if (!cancel && period>INT_MAX) return STATUS_INVALID_PARAMETER;
    if (!cancel && expire<0) {
        /* Wine stores relative timers as negative absolute monotonic ticks.
         * Keep that timestamp representable, including the scheduler's
         * millisecond rounding and the next tick of a periodic timer. */
        int64_t earliest=monotonic_time-INT64_MAX+9999+(int64_t)period*10000;
        if (expire<earliest) expire=earliest;
    }
    clear_error();
    struct waitable_timer *timer=(struct waitable_timer *)get_handle_obj(current->process,handle,TIMER_MODIFY_STATE,&timer_ops);
    if (!timer) return get_error();
    if (cancel) waitable_cancel_timer(timer);
    else waitable_set_timer(timer,expire,period,0,0);
    release_object(timer);
    return get_error();
}

/* Working set targets are advisory. The browser owns physical residency
 * and the VM has no evictable guest pages. A trim preserves both targets.
 * Do not promise hard limits that the VM could not enforce. */
EXPORT("processWorkingSet") unsigned process_working_set(unsigned tid,unsigned handle,unsigned set,
                                                        uint64_t low,uint64_t high,unsigned flags)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    struct process *target=get_process_from_handle(handle,set ? PROCESS_SET_QUOTA : PROCESS_QUERY_LIMITED_INFORMATION);
    if (!target) return get_error();
    struct guest_process *p=(struct guest_process *)target;
    const unsigned min_flags=QUOTA_LIMITS_HARDWS_MIN_ENABLE|QUOTA_LIMITS_HARDWS_MIN_DISABLE;
    const unsigned max_flags=QUOTA_LIMITS_HARDWS_MAX_ENABLE|QUOTA_LIMITS_HARDWS_MAX_DISABLE;
    unsigned status=0;
    if (!set) {
        result[0]=(unsigned)p->working_min;
        result[1]=p->working_min>>32;
        result[2]=(unsigned)p->working_max;
        result[3]=p->working_max>>32;
    } else if (!low || low>high || (flags&min_flags)==min_flags || (flags&max_flags)==max_flags) {
        status=STATUS_INVALID_PARAMETER;
    } else if (flags&(QUOTA_LIMITS_HARDWS_MIN_ENABLE|QUOTA_LIMITS_HARDWS_MAX_ENABLE)) {
        status=STATUS_NOT_SUPPORTED;
    } else if (low!=UINT64_MAX || high!=UINT64_MAX) {
        const uint64_t floor=20*get_page_size(), ceiling=0x7fffffff0000ULL;
        const uint64_t mask=~(uint64_t)(get_page_size()-1);
        if (low>ceiling) status=STATUS_INVALID_PARAMETER;
        else {
            p->working_min=max(floor,low&mask);
            p->working_max=min(ceiling,max(floor,high&mask));
        }
    }
    release_object(target);
    return status;
}

EXPORT("call") unsigned call(unsigned tid, unsigned op, unsigned handle, unsigned timeout)
{
    current = get_ptid_entry(tid);
    struct process *p = current->process;
    if (op == RPC_THREAD_IS_LAST) { result[0] = last_thread(); return 0; }
    if (op == RPC_THREAD_CREATE) {
        struct new_thread_reply reply = {0};
        clear_error();
        /* The caller may configure a thread it just created before resuming it. */
        req_new_thread(&(struct new_thread_request){.process=~0u,.access=SYNCHRONIZE|THREAD_QUERY|
            THREAD_SET_INFORMATION|THREAD_SET_LIMITED_INFORMATION|THREAD_GET_CONTEXT|THREAD_SET_CONTEXT|RESUME,
            .flags=handle}, &reply);
        result[0]=reply.handle;
        result[1]=reply.tid;
        return get_error();
    }
    if (op == RPC_THREAD_START) return worker_wait(0,0,INFINITE);
    if (op == RPC_THREAD_EXIT) {
        result[0] = last_thread();
        if (!result[0]) {
            clear_error();
            struct terminate_thread_reply reply = {0};
            req_terminate_thread(&(struct terminate_thread_request){.handle=handle,.exit_code=timeout},&reply);
            if (!reply.self) return get_error();
            kill_thread(current,0);
        }
        return 0;
    }
    clear_error();
    switch (op) {
    case RPC_COMPOSITION_SURFACE_CREATE: {
        if (handle&~composition_type.valid_access) return STATUS_ACCESS_DENIED;
        if (!next_composition_key) return STATUS_INTEGER_OVERFLOW;
        struct composition_surface *surface=alloc_object(&composition_surface_ops);
        if (!surface) return get_error();
        surface->binding=0;
        surface->presentation_key=next_composition_key++;
        surface->resource=NULL;
        result[0]=alloc_handle_no_access_check(p,surface,handle,0);
        release_object(surface);
        return get_error();
    }
    case RPC_COMPOSITION_TOKEN_ORIGIN: {
        struct composition_token *token=(struct composition_token *)
            get_handle_obj(p,handle,1,&composition_token_ops);
        if (!token) return get_error();
        unsigned status=STATUS_INVALID_PARAMETER;
        if (!token->submitted && token->count) {
            token->updates[token->count-1].origin=timeout;
            status=STATUS_SUCCESS;
        }
        release_object(token);
        return status;
    }
    case RPC_COMPOSITION_PRESENT:
    case RPC_COMPOSITION_TOKEN_ENTRY: {
        struct composition_token *token=(struct composition_token *)
            get_handle_obj(p,handle,1,&composition_token_ops);
        if (!token) return get_error();
        unsigned status=STATUS_INVALID_HANDLE;
        unsigned index=op==RPC_COMPOSITION_PRESENT ? 0 : timeout;
        /* D3D11 selects one source allocation from the group. Its order
         * need not match the dirty rectangle list used by DComp. */
        uint64_t owner=((struct guest_process *)p)->warp_resource_owner;
        if (op==RPC_COMPOSITION_PRESENT) {
            if (!token->submitted) for (unsigned i=0;i<token->count;i++) {
                struct warp_resource *resource=(struct warp_resource *)token->updates[i].resource;
                if (resource->owner==owner && resource->backing==timeout) {
                    token->submitted=1;
                    status=STATUS_SUCCESS;
                    break;
                }
            }
        } else if (token->submitted && index<token->count) {
            struct warp_resource *resource=(struct warp_resource *)token->updates[index].resource;
            if (resource->owner==owner) status=STATUS_SUCCESS;
        }
        if (!status) {
            struct composition_update *update=&token->updates[index];
            result[0]=update->binding;
            result[1]=((struct warp_resource *)update->resource)->backing;
            result[2]=token->count;
            result[3]=update->origin;
        }
        release_object(token);
        return status;
    }
    case RPC_COMPOSITION_LOOKUP_SURFACE: {
        struct composition_surface *surface=(struct composition_surface *)
            get_handle_obj(p,handle,1,&composition_surface_ops);
        if (!surface) return get_error();
        struct warp_resource *resource=(struct warp_resource *)surface->resource;
        if (resource && resource->owner==((struct guest_process *)p)->warp_resource_owner) {
            result[0]=surface->binding;
            result[1]=resource->backing;
        } else set_error(STATUS_INVALID_HANDLE);
        release_object(surface);
        return get_error();
    }
    case RPC_COMPOSITION_CREATE_TOKEN: {
        struct composition_surface *surface=(struct composition_surface *)
            get_handle_obj(p,handle,2,&composition_surface_ops);
        if (!surface) return get_error();
        struct warp_resource *resource=(struct warp_resource *)surface->resource;
        unsigned status=STATUS_INVALID_HANDLE;
        if (resource && resource->owner==((struct guest_process *)p)->warp_resource_owner) {
            struct composition_token *token=timeout ?
                (struct composition_token *)get_handle_obj(p,timeout,1,&composition_token_ops) :
                alloc_object(&composition_token_ops);
            status=get_error();
            if (token) {
                if (!timeout) {
                    token->updates=NULL;
                    token->capacity=token->count=token->submitted=0;
                }
                if (token->submitted || token->count>=WARP_KMT_HANDLE_LIMIT) status=STATUS_INVALID_PARAMETER;
                else if (token->count==token->capacity) {
                    unsigned capacity=token->capacity ? 2*token->capacity : 1;
                    struct composition_update *updates=mem_alloc(capacity*sizeof(*updates));
                    if (!updates) status=STATUS_NO_MEMORY;
                    else {
                        if (token->count) memcpy(updates,token->updates,token->count*sizeof(*updates));
                        free(token->updates);
                        token->updates=updates;
                        token->capacity=capacity;
                    }
                }
                if (!status) {
                    token->updates[token->count++]=(struct composition_update){
                        grab_object(surface->resource),surface->binding,0};
                    result[0]=timeout ? timeout : alloc_handle_no_access_check(p,token,1,0);
                    result[1]=surface->binding;
                    status=get_error();
                }
                release_object(token);
            }
        }
        release_object(surface);
        return status;
    }
    case RPC_COMPOSITION_SURFACE_BIND: {
        struct composition_surface *surface=(struct composition_surface *)
            get_handle_obj(p,handle,2,&composition_surface_ops);
        if (!surface) return get_error();
        if (!timeout) {
            if (surface->resource) release_object(surface->resource);
            surface->resource=NULL;
            surface->binding=0;
            release_object(surface);
            return STATUS_SUCCESS;
        }
        struct warp_resource *resource=(struct warp_resource *)get_handle_obj(p,timeout,0,&warp_resource_ops);
        unsigned status=get_error();
        if (resource) {
            if (resource->owner!=((struct guest_process *)p)->warp_resource_owner) {
                release_object(resource);
                status=STATUS_ACCESS_DENIED;
            } else {
                if (surface->resource) release_object(surface->resource);
                surface->resource=&resource->object;
                surface->binding=next_composition_key++;
                result[0]=surface->binding;
            }
        }
        release_object(surface);
        return status;
    }
    case RPC_COMPOSITION_INPUT_CREATE: {
        struct window *window=get_user_object(handle,NTUSER_OBJ_WINDOW);
        if (!window || window->handle!=handle || window->thread!=current || window->in_destroy)
            return STATUS_INVALID_HANDLE;
        struct composition_input_sink *sink=alloc_object(&composition_input_ops);
        if (!sink) return get_error();
        sink->hwnd=handle;
        result[0]=alloc_handle_no_access_check(p,sink,1,0);
        release_object(sink);
        return get_error();
    }
    case RPC_COMPOSITION_INPUT_CLOSE: {
        struct object *sink=get_handle_obj(p,handle,0,&composition_input_ops);
        if (!sink) return get_error();
        release_object(sink);
        close_handle(p,handle);
        return get_error();
    }
    case RPC_TERMINATE_TARGET: {
        struct process *target=get_process_from_handle(handle,PROCESS_TERMINATE);
        if (!target) return get_error();
        result[0]=(target==p);
        if (target!=p) {
            if (target->is_terminating) set_error(STATUS_PROCESS_IS_TERMINATING);
            else terminate_job_process(target,timeout);
        }
        release_object(target);
        break;
    }
    case RPC_PROCESS_TERMINATE: {
        struct terminate_process_reply reply = {0};
        req_terminate_process(&(struct terminate_process_request){.handle=handle,.exit_code=timeout}, &reply);
        result[0] = reply.exit_code;
        break;
    }
    case RPC_EVENT_CREATE: {
        /* In-process unnamed objects only. Allocating a fresh event cannot
         * access objects belonging to another process or the native host. */
        if (timeout & ~7u) return STATUS_INVALID_PARAMETER;
        struct event_init_data data = { .manual_reset=!!(timeout&1), .initial_state=!!(timeout&2) };
        struct object *event = alloc_object(&event_ops);
        if (!event) return get_error();
        result[0]=0;
        if (event_init(event,&data))
            result[0]=alloc_handle_no_access_check(p,event,handle,timeout&4 ? OBJ_INHERIT : 0);
        release_object(event);
        return get_error();
    }
    case RPC_EVENT_CHANGE: {
        if (timeout > 2) return STATUS_INVALID_PARAMETER;
        struct event *event=get_event_obj(p,handle,EVENT_MODIFY_STATE);
        if (!event) return get_error();
        result[0]=((struct event_sync *)event->sync)->signaled;
        /* Wine server/event.c pulses under the server lock. Only waiters
         * already queued when set_event runs can observe the signal. */
        if (timeout) set_event(event);
        if (timeout!=1) reset_event(event);
        release_object(event);
        break;
    }
    case RPC_WARP_VALIDATE_SUBMIT_EVENT: {
        struct event *event=get_event_obj(p,handle,EVENT_MODIFY_STATE);
        if (!event) return get_error();
        unsigned status=((struct event_sync *)event->sync)->manual ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
        /* The second RPC argument is the optional WARP start gate. Compare
         * the objects themselves so a duplicated completion handle cannot
         * cause an early completion signal. */
        if (!status && !timeout)
            status=track_warp_batch((struct guest_process *)p,event,&result[0]);
        else if (!status) {
            struct event *start=get_event_obj(p,timeout,EVENT_MODIFY_STATE);
            if (!start) status=get_error();
            else {
                if (start==event || !((struct event_sync *)start->sync)->manual)
                    status=STATUS_NOT_SUPPORTED;
                else if (!(status=track_warp_batch((struct guest_process *)p,event,&result[0])))
                    set_event(start);
                release_object(start);
            }
        }
        release_object(event);
        return status;
    }
    case RPC_WARP_ENQUEUE_CPU_EVENT:
        return enqueue_warp_event(p,handle,timeout);
    case RPC_RELEASE_SEMAPHORE: {
        if (!timeout || timeout>INT_MAX) return STATUS_INVALID_PARAMETER;
        struct semaphore *sem=(struct semaphore *)get_handle_obj(p,handle,SEMAPHORE_MODIFY_STATE,&semaphore_ops);
        if (!sem) return get_error();
        release_semaphore((struct semaphore_sync *)sem->sync,timeout,&result[0]);
        release_object(sem);
        break;
    }
    case RPC_RELEASE_MUTANT: {
        struct mutex *mutex=(struct mutex *)get_handle_obj(p,handle,SYNCHRONIZE,&mutex_ops);
        if (!mutex) return get_error();
        struct mutex_sync *sync=(struct mutex_sync *)mutex->sync;
        result[0]=sync->count;
        do_release(sync,current,1);
        release_object(mutex);
        break;
    }
    case RPC_OPEN_BASE_DIRECTORY:
        if (timeout==1 || timeout==2) {
            unsigned access=timeout==1 ? DIRECTORY_CREATE_OBJECT : DIRECTORY_TRAVERSE;
            struct object *directory=get_handle_obj(p,handle,access,&base_directory_ops);
            if (!directory) return get_error();
            release_object(directory);
            return STATUS_SUCCESS;
        }
        if ((handle & ~DIRECTORY_ALL_ACCESS) || timeout) return STATUS_ACCESS_DENIED;
        if (!base_directory && !(base_directory=alloc_object(&base_directory_ops))) return get_error();
        result[0]=alloc_handle_no_access_check(p,base_directory,handle,0);
        return get_error();
    case RPC_DUP_PROCESS_SELF:
        /* This object is the requesting guest process itself, not the
         * browser, daemon or any native Windows process. */
        if ((handle & ~PROCESS_ALL_ACCESS) || (timeout & ~OBJ_INHERIT)) return STATUS_ACCESS_DENIED;
        result[0]=alloc_handle_no_access_check(p,p,handle,timeout);
        return get_error();
    case RPC_COMPARE_OBJECTS: {
        struct compare_objects_request req={.first=handle,.second=timeout};
        struct compare_objects_reply reply;
        req_compare_objects(&req,&reply);
        return get_error();
    }
    case RPC_DUP_SOURCE_PROCESS:
    case RPC_DUP_SOURCE_EVENT: {
        struct process *source=get_process_from_handle(handle,PROCESS_DUP_HANDLE);
        if (!source) return get_error();
        if (op==RPC_DUP_SOURCE_PROCESS) result[0]=get_process_id(source);
        else {
            struct event *event=get_event_obj(source,timeout,0);
            if (event) {
                struct handle_entry *entry=get_handle(source,timeout);
                if (entry) result[0]=alloc_handle_entry(p,entry->ptr,entry->access&~RESERVED_ALL,0);
                else set_error(STATUS_INVALID_HANDLE);
                release_object(event);
            }
        }
        release_object(source);
        return get_error();
    }
    case RPC_DUP_LOCAL_OBJECT: {
        /* Wine duplicate_handle's same-process, same-access branch. */
        if (timeout&~OBJ_INHERIT) return STATUS_INVALID_PARAMETER;
        struct handle_entry *entry=get_handle(p,handle);
        if (!entry) return STATUS_INVALID_HANDLE;
        result[0]=alloc_handle_entry(p,entry->ptr,entry->access&~RESERVED_ALL,timeout);
        return get_error();
    }
    case RPC_WARP_SHARE_RESOURCE:
        return share_warp_resource((struct guest_process *)p,handle,timeout);
    case RPC_WARP_QUERY_RESOURCE:
        return query_warp_resource((struct guest_process *)p,handle);
    case RPC_WARP_RESOURCE_LIVE:
        result[0]=warp_resource_live((struct guest_process *)p,handle);
        return STATUS_SUCCESS;
    case RPC_COMPOSITION_SET_EVENT:
    case RPC_COMPOSITION_SIGNAL_EVENT: {
        if (timeout>=COMPOSITION_CHANNEL_LIMIT) return STATUS_INVALID_PARAMETER;
        struct event **slot=&((struct guest_process *)p)->commit_events[timeout];
        if (op==RPC_COMPOSITION_SIGNAL_EVENT) {
            if (*slot) set_event(*slot);
        } else {
            struct event *event=handle ? get_event_obj(p,handle,EVENT_MODIFY_STATE) : NULL;
            if (handle && !event) return get_error();
            if (*slot) release_object(*slot);
            *slot=event;
        }
        return STATUS_SUCCESS;
    }
    case RPC_COMPOSITION_EXPORT_RESOURCE:
        result[1]=handle;
        return create_composition_share(p,0,0,timeout,&result[1],&result[0]);
    case RPC_COMPOSITION_OPEN_RESOURCE: {
        struct shared_composition *share=(struct shared_composition *)
            get_handle_obj(p,handle,1,&composition_ops);
        if (!share) return get_error();
        if (share->owner_pid!=p->id) set_error(STATUS_ACCESS_DENIED);
        else {
            result[0]=share->key;
            result[1]=share->hwnd;
            result[2]=share->plane;
            result[3]=share->resource_type;
        }
        release_object(share);
        return get_error();
    }
    case RPC_OBJECT_INFO: {
        struct object *obj=get_handle_obj(p,handle,0,NULL);
        if (!obj) return get_error();
        const struct type_descr *type=obj->ops->type;
        if (timeout==2) {
            if (!type->name.len || type->name.len>=sizeof(queried_type.name)) {
                release_object(obj);
                return STATUS_NOT_SUPPORTED;
            }
            queried_type=(struct guest_object_type){type->mapping.read,type->mapping.write,
                type->mapping.exec,type->mapping.all,type->valid_access,type->name.len};
            memcpy(queried_type.name,type->name.str,type->name.len);
            result[0]=type->obj_count;
            result[1]=type->handle_count;
            result[2]=type->obj_max;
            result[3]=type->handle_max;
        } else {
            const struct handle_entry *entry=handle>=~1u ? NULL : get_handle(p,handle);
            result[0]=entry ? entry->access&~RESERVED_ALL : type->valid_access;
            result[1]=obj->handle_count;
            result[2]=obj->refcount;
            result[3]=entry ? ((entry->access&RESERVED_INHERIT) ? OBJ_INHERIT : 0) |
                              ((entry->access&RESERVED_CLOSE_PROTECT) ? OBJ_PROTECT_CLOSE : 0) : 0;
        }
        release_object(obj);
        return get_error();
    }
    case RPC_DCOMP_QUERY_SHARED: {
        struct object *obj=get_handle_obj(p,handle,0,NULL);
        if (!obj) return get_error();
        if (obj->ops!=&composition_ops && obj->ops!=&composition_surface_ops) {
            release_object(obj);
            return STATUS_NOT_SUPPORTED;
        }
        if (timeout==2) { /* ObjectTypeInformation */
            result[0]=composition_type.obj_count;
            result[1]=composition_type.handle_count;
            result[2]=composition_type.obj_max;
            result[3]=composition_type.handle_max;
        } else {
            result[0]=get_handle_access(p,handle);
            result[1]=obj->handle_count;
            result[2]=obj->refcount;
        }
        release_object(obj);
        return get_error();
    }
    case RPC_NATIVE_OBJECT_CLOSE: {
        struct object *obj=get_handle_obj(p,handle,0,NULL);
        if (!obj) return get_error();
        int accepted=obj->ops==&event_ops || obj->ops==&process_ops || obj->ops==&thread_ops ||
            obj->ops==&base_directory_ops || obj->ops==&mutex_ops || obj->ops==&semaphore_ops || obj->ops==&job_ops ||
            obj->ops==&composition_ops || obj->ops==&completion_ops || obj->ops==&completion_reserve_ops ||
            obj->ops==&wait_packet_ops || obj->ops==&alpc_port_ops || obj->ops==&timer_ops ||
            obj->ops==&power_request_ops || obj->ops==&warp_resource_ops || obj->ops==&composition_surface_ops ||
            obj->ops==&composition_token_ops;
        release_object(obj);
        if (!accepted) return STATUS_INVALID_HANDLE;
        req_close_handle(&(struct close_handle_request){.handle=handle},NULL);
        break;
    }
    case RPC_OBJECT_CLOSE:
        req_close_handle(&(struct close_handle_request){.handle=handle},NULL);
        break;
    case RPC_PROCESS_SUSPEND:
        req_suspend_process(&(struct suspend_process_request){.handle=handle},NULL);
        break;
    case RPC_PROCESS_RESUME:
        req_resume_process(&(struct resume_process_request){.handle=handle},NULL);
        break;
    case RPC_THREAD_RESUME: {
        struct resume_thread_reply reply = {0};
        req_resume_thread(&(struct resume_thread_request){.handle=handle}, &reply);
        result[0] = reply.count;
        break;
    }
    case RPC_THREAD_SUSPEND: {
        /* Wine owns suspend counts and access checks. The broker also
         * gates the target worker at process execution checkpoints. */
        struct suspend_thread_reply reply = {0};
        req_suspend_thread(&(struct suspend_thread_request){.handle=handle}, &reply);
        result[0] = reply.count;
        break;
    }
    case RPC_PROCESS_EXIT_CODE: {
        struct get_process_info_reply reply = {0};
        req_get_process_info(&(struct get_process_info_request){.handle=handle}, &reply);
        result[0] = reply.exit_code;
        break;
    }
    case RPC_PROCESS_VM_READ_ID:
    case RPC_PROCESS_VM_QUERY_ID: {
        struct process *target=get_process_from_handle(handle,op==RPC_PROCESS_VM_READ_ID ?
                                                       PROCESS_VM_READ : PROCESS_QUERY_INFORMATION);
        if (!target) return get_error();
        result[0]=get_process_id(target);
        release_object(target);
        break;
    }
    case RPC_OPEN_PROCESS:
    case RPC_OPEN_INHERITABLE_PROCESS: {
        struct process *target=get_process_from_id(handle);
        if (!target) return get_error();
        /* This object table contains only guest processes. Keep access bits
         * on the Wine handle so later operations can enforce them. */
        unsigned access=timeout;
        if (access&(PROCESS_QUERY_INFORMATION|MAXIMUM_ALLOWED|GENERIC_ALL))
            access|=PROCESS_QUERY_LIMITED_INFORMATION;
        result[0]=alloc_handle_no_access_check(p,target,access,
                                                op==RPC_OPEN_INHERITABLE_PROCESS ? OBJ_INHERIT : 0);
        release_object(target);
        break;
    }
    case RPC_PROCESS_HANDLE_COUNT: {
        struct process *target=get_process_from_handle(handle,timeout ? PROCESS_QUERY_INFORMATION :
                                                                       PROCESS_QUERY_LIMITED_INFORMATION);
        if (!target) return get_error();
        /* Wine's get_handle_table_count returns the allocated capacity.
         * ProcessHandleCount and ProcessHandleTable count only live slots.
         * The broker iterates the chunks without scheduling other requests. */
        const struct handle_table *table=target->handles;
        unsigned count=0,cursor=timeout ? timeout-1 : 0;
        result[2]=0;
        if (table) for (;cursor<(unsigned)(table->last+1);cursor++) {
            if (!table->entries[cursor].ptr) continue;
            if (timeout && count==ARRAY_SIZE(active_handles)) {
                result[2]=cursor+1;
                break;
            }
            if (timeout) active_handles[count]=index_to_handle(cursor);
            ++count;
        }
        result[0]=count;
        result[1]=get_process_id(target);
        release_object(target);
        break;
    }
    case RPC_PROCESS_DEBUG_PORT: {
        struct process *target=get_process_from_handle(handle,PROCESS_QUERY_LIMITED_INFORMATION);
        if (!target) return get_error();
        result[0]=!!target->debug_obj;
        release_object(target);
        break;
    }
    case RPC_PROCESS_QUERY_ID: {
        struct get_process_info_reply reply={0};
        req_get_process_info(&(struct get_process_info_request){.handle=handle},&reply);
        result[0]=reply.pid;
        result[1]=reply.ppid;
        result[2]=reply.base_priority;
        result[3]=reply.exit_code;
        break;
    }
    case RPC_QUERY_PROCESS_MACHINE: {
        struct process *target=get_process_from_handle(handle,PROCESS_QUERY_LIMITED_INFORMATION);
        if (!target) return get_error();
        result[0]=target->machine==native_machine ? IMAGE_FILE_MACHINE_UNKNOWN : target->machine;
        result[1]=native_machine;
        release_object(target);
        break;
    }
    case RPC_THREAD_TIMES: {
        if (timeout>3) return STATUS_INVALID_PARAMETER;
        if (timeout==1 || timeout==3) {
            struct process *target=get_process_from_handle(handle,PROCESS_QUERY_LIMITED_INFORMATION);
            if (!target) return get_error();
            const struct guest_process *owner=(struct guest_process *)target;
            const uint64_t retired=timeout==3 ? owner->retired_cycles : owner->retired_user_time;
            result[0]=(unsigned)target->start_time;
            result[1]=(uint64_t)target->start_time >> 32;
            result[2]=(unsigned)target->end_time;
            result[3]=(uint64_t)target->end_time >> 32;
            result[4]=0;
            result[5]=get_process_id(target);
            result[6]=(unsigned)retired;
            result[7]=retired >> 32;
            release_object(target);
            break;
        }
        struct thread *target=get_thread_from_handle(handle,THREAD_QUERY_LIMITED_INFORMATION);
        if (!target) return get_error();
        result[0]=(unsigned)target->creation_time;
        result[1]=(uint64_t)target->creation_time >> 32;
        result[2]=(unsigned)target->exit_time;
        result[3]=(uint64_t)target->exit_time >> 32;
        result[4]=get_thread_id(target);
        result[5]=get_process_id(target->process);
        const uint64_t count=timeout==2 ? target->guest_cycles : target->guest_user_time;
        result[6]=(unsigned)count;
        result[7]=count >> 32;
        release_object(target);
        break;
    }
    case RPC_EXECUTION_STATE: {
        /* A zero argument queries the virtual desktop. A terminated thread
         * can outlive its requests while another process owns its handle. */
        if (!timeout) {
            struct thread *thread;
            result[0]=ES_USER_PRESENT;
            if (active_power_objects[PowerRequestDisplayRequired]) result[0]|=ES_DISPLAY_REQUIRED;
            if (active_power_objects[PowerRequestSystemRequired]) result[0]|=ES_SYSTEM_REQUIRED;
            LIST_FOR_EACH_ENTRY(thread,&thread_list,struct thread,entry)
                if (thread->state!=TERMINATED)
                    result[0]|=thread->guest_execution_state & (ES_SYSTEM_REQUIRED|ES_DISPLAY_REQUIRED);
            break;
        }
        const unsigned away_mode=0x40; /* ES_AWAYMODE_REQUIRED */
        if ((timeout&~(ES_SYSTEM_REQUIRED|ES_DISPLAY_REQUIRED|ES_CONTINUOUS|away_mode)) ||
            ((timeout&away_mode) && !(timeout&ES_CONTINUOUS))) return STATUS_INVALID_PARAMETER;
        result[0]=current->guest_execution_state|ES_CONTINUOUS;
        /* One-time activity only resets an idle timer. This virtual desktop
         * never sleeps and does not control the host's display or timers. */
        if (timeout&ES_CONTINUOUS) current->guest_execution_state=timeout&~ES_CONTINUOUS;
        break;
    }
    case RPC_PROCESS_POWER: {
        struct process *target=get_process_from_handle(handle,timeout ? PROCESS_SET_INFORMATION :
                                                                       PROCESS_QUERY_LIMITED_INFORMATION);
        if (!target) return get_error();
        struct guest_process *owner=(struct guest_process *)target;
        /* Execution speed and timer resolution are scheduling hints, not
         * a request to change the host's power plan or system timers. */
        if (timeout) {
            if ((timeout&~0x505u)!=0x10000u || ((timeout>>8)&~timeout&5u))
                set_error(STATUS_INVALID_PARAMETER);
            else owner->power_throttling=timeout&0x505u;
        }
        result[0]=owner->power_throttling;
        release_object(target);
        break;
    }
    case RPC_PROCESS_PRIORITY_CLASS: {
        if (!timeout) {
            struct get_process_info_reply reply={0};
            req_get_process_info(&(struct get_process_info_request){.handle=handle},&reply);
            result[0]=reply.priority;
        } else {
            if (timeout>PROCESS_PRIOCLASS_ABOVE_NORMAL) return STATUS_INVALID_PARAMETER;
            struct process *target=get_process_from_handle(handle,PROCESS_SET_INFORMATION);
            if (!target) return get_error();
            set_process_priority(target,timeout);
            release_object(target);
        }
        break;
    }
    case RPC_SHELL_COUNTER: {
        /* SHCore uses an index, unlike SHLWAPI's semaphore handles.
         * The server serializes updates for this guest desktop. */
        static unsigned counters[59], fallback;
        unsigned index=handle>>2;
        if (index>=59) result[0]=++fallback;
        else {
            switch (handle&3) {
            case 1: ++counters[index]; break;
            case 2: --counters[index]; break;
            case 3: counters[index]=timeout; break;
            }
            result[0]=counters[index];
        }
        break;
    }
    case RPC_CHILD_MEMORY: {
        unsigned access;
        switch (timeout) {
        case CHILD_READ: access=PROCESS_VM_READ; break;
        case CHILD_WRITE: access=PROCESS_VM_WRITE|PROCESS_VM_OPERATION; break;
        case CHILD_QUERY: access=PROCESS_QUERY_INFORMATION; break;
        case CHILD_ALLOCATE: case CHILD_FREE: case CHILD_PROTECT: access=PROCESS_VM_OPERATION; break;
        default: return STATUS_INVALID_PARAMETER;
        }
        struct process *child=get_process_from_handle(handle,access);
        if (!child) return get_error();
        result[0]=get_process_id(child);
        release_object(child);
        break;
    }
    case RPC_GET_THREAD_TOKEN:
    case RPC_SET_THREAD_TOKEN: {
        struct thread *target=get_thread_from_handle(handle,
            op==RPC_SET_THREAD_TOKEN ? THREAD_SET_THREAD_TOKEN : THREAD_QUERY_LIMITED_INFORMATION);
        if (!target) return get_error();
        if (target->state!=RUNNING) set_error(STATUS_THREAD_IS_TERMINATING);
        else if (!is_thread_suspended(target)) set_error(STATUS_NOT_SUPPORTED);
        else {
            result[0]=get_process_id(target->process);
            result[1]=target->id;
        }
        release_object(target);
        break;
    }
    case RPC_THREAD_CONTEXT_TARGET:
    case RPC_THREAD_SCHEDULING_TARGET: {
        const unsigned access=op==RPC_THREAD_CONTEXT_TARGET ? (timeout ? THREAD_SET_CONTEXT : THREAD_GET_CONTEXT) :
                              timeout ? THREAD_SET_LIMITED_INFORMATION : THREAD_QUERY_LIMITED_INFORMATION;
        struct thread *thread = get_thread_from_handle(handle,access);
        if (!thread) return get_error();
        if (thread->process!=p) set_error(STATUS_NOT_SUPPORTED);
        else if (thread->state!=RUNNING) set_error(STATUS_THREAD_IS_TERMINATING);
        else if (op==RPC_THREAD_CONTEXT_TARGET && !is_thread_suspended(thread)) set_error(STATUS_NOT_SUPPORTED);
        else result[0]=thread->id;
        release_object(thread);
        break;
    }
    case RPC_THREAD_EXIT_CODE:
    case RPC_THREAD_QUERY_ID:
    case RPC_GET_THREAD_BOOST:
    case RPC_GET_THREAD_PRIORITY: {
        struct get_thread_info_reply reply = {0};
        req_get_thread_info(&(struct get_thread_info_request){.handle=handle}, &reply);
        if (op==RPC_THREAD_QUERY_ID) result[0]=reply.tid;
        else if (op==RPC_GET_THREAD_BOOST) result[0]=!!(reply.flags & GET_THREAD_INFO_FLAG_DISABLE_BOOST);
        else if (op==RPC_GET_THREAD_PRIORITY) result[0]=reply.base_priority;
        else result[0]=reply.exit_code;
        break;
    }
    case RPC_OPEN_THREAD:
    case RPC_OPEN_INHERITABLE_THREAD: {
        struct thread *target=get_thread_from_id(handle);
        if (!target) return get_error();
        unsigned access=timeout;
        if (access & (MAXIMUM_ALLOWED | GENERIC_ALL)) access=THREAD_ALL_ACCESS;
        if (access & GENERIC_READ) access|=STANDARD_RIGHTS_READ|THREAD_QUERY_INFORMATION|THREAD_GET_CONTEXT;
        if (access & GENERIC_WRITE) access|=STANDARD_RIGHTS_WRITE|THREAD_SET_INFORMATION|THREAD_SET_CONTEXT|
            THREAD_SUSPEND_RESUME|THREAD_TERMINATE|0x04;
        if (access & GENERIC_EXECUTE) access|=STANDARD_RIGHTS_EXECUTE|SYNCHRONIZE|THREAD_RESUME|
            THREAD_QUERY_LIMITED_INFORMATION;
        if (access & THREAD_QUERY_INFORMATION) access|=THREAD_QUERY_LIMITED_INFORMATION;
        if (access & THREAD_SET_INFORMATION) access|=THREAD_SET_LIMITED_INFORMATION;
        result[0]=alloc_handle_no_access_check(p,target,access&THREAD_ALL_ACCESS,
                                               op==RPC_OPEN_INHERITABLE_THREAD ? OBJ_INHERIT : 0);
        result[1]=get_process_id(target->process);
        release_object(target);
        break;
    }
    case RPC_SET_THREAD_BOOST:
    case RPC_SET_THREAD_PRIORITY: {
        struct thread *target=get_thread_from_handle(handle,THREAD_SET_INFORMATION);
        if (!target) return get_error();
        unsigned status=0;
        /* Guest priority policy belongs to the Wine thread, including
         * suspended threads. The host scheduler owns browser workers. */
        if (op==RPC_SET_THREAD_BOOST) target->disable_boost=!!timeout;
        else status=set_thread_base_priority(target,(int)timeout);
        release_object(target);
        return status;
    }
    case RPC_GET_HANDLE_FLAGS: {
        result[0]=set_handle_flags(p,handle,timeout&3,(timeout>>16)&3);
        break;
    }
    case RPC_OBJECT_WAIT: return worker_wait(handle,1,timeout);
    case RPC_OBJECT_WAIT_ALERTABLE: return worker_wait_ex(handle,1,timeout,SELECT_ALERTABLE);
    default: return STATUS_INVALID_PARAMETER;
    }
    return get_error();
}
