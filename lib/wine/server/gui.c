timeout_t monotonic_counter(void) { return monotonic_time; }
static session_shm_t display_session;
session_shm_t *shared_session = &display_session;
volatile void *alloc_shared_object(mem_size_t bytes)
{
    shared_object_t *obj=mem_alloc(offsetof(shared_object_t,shm)+bytes);
    return obj ? &obj->shm : NULL;
}
void free_shared_object(volatile void *shm)
{
    if (shm) free((void *)CONTAINING_RECORD(shm,shared_object_t,shm));
}
struct obj_locator get_shared_object_locator(volatile void *shm)
{
    return (struct obj_locator){.offset=(uintptr_t)shm};
}
__attribute__((import_module("transport"),import_name("keysChanged")))
extern void transport_keys_changed(void);
#include "wine-gui.inc"
#include "gui-clipboard.h"
#include "gui-win-event.h"

struct desktop *get_thread_desktop(struct thread *thread, unsigned int access)
{
    return display_desktop ? (struct desktop *)grab_object(display_desktop) : NULL;
}

/* Like Wine, a process default or a handle assigned to a thread is borrowed. */
static int desktop_close_handle(struct object *obj,struct process *process,obj_handle_t handle)
{
    struct thread *thread;
    if (process->desktop==handle || process->winstation==handle) return 0;
    LIST_FOR_EACH_ENTRY(thread,&process->thread_list,struct thread,proc_entry)
        if (thread->desktop==handle) return 0;
    return 1;
}
static void dispose_input(struct object *obj)
{
    struct thread_input *in=(struct thread_input *)obj;
    free_shared_object(in->shared);
    empty_msg_list(&in->msg_list);
    if (in->desktop->foreground_input==in) {
        in->desktop->foreground_input=NULL;
        transport_keys_changed();
    }
    release_object(in->desktop);
}
static void dispose_queue(struct object *obj)
{
    struct msg_queue *q=(struct msg_queue *)obj;
    struct timer *timer,*next;
    LIST_FOR_EACH_ENTRY_SAFE(timer,next,&q->pending_timers,struct timer,entry) free_timer(q,timer);
    LIST_FOR_EACH_ENTRY_SAFE(timer,next,&q->expired_timers,struct timer,entry) free_timer(q,timer);
    struct hotkey *hotkey,*next_hotkey;
    LIST_FOR_EACH_ENTRY_SAFE(hotkey,next_hotkey,&q->input->desktop->hotkeys,struct hotkey,entry) {
        if (hotkey->queue!=q) continue;
        list_remove(&hotkey->entry);
        free(hotkey);
    }
    empty_msg_list(&q->msg_list[POST_MESSAGE]);
    empty_msg_list(&q->msg_list[SEND_MESSAGE]);
    while (!list_empty(&q->send_result))
        remove_result_from_sender(LIST_ENTRY(list_head(&q->send_result),struct message_result,sender_entry));
    while (q->recv_result) reply_message(q,0,STATUS_ACCESS_DENIED,1,NULL,0);
    free_shared_object(q->shared);
    if (q->sync) release_object(q->sync);
    release_object(q->input);
}
static void dispose_window(struct object *obj)
{
    struct window *w=(struct window *)obj;
    if (w->update_region) free_region(w->update_region);
    if (w->win_region) free_region(w->win_region);
    free(w->scrollbars);
    destroy_properties(w);
    free(w->text);
    free_shared_object(w->shared);
}
static void release_foreground_keys(struct desktop *desktop);
static unsigned foreground_grantee;

static void update_foreground_grant(unsigned input_pid)
{
    if (foreground_grantee!=input_pid) foreground_grantee=0;
}
/* Only the explicitly opted initial GUI thread can ever record a packet.
 * No guest pointer or app-posted message constitutes an input witness. */
static struct { unsigned tid,hwnd,lparam; } edit_packet_witness;
static struct { unsigned tid,hwnd,key,lparam,time,character; } host_text_witness;
static void revoke_removed_key(unsigned tid)
{
    if (edit_packet_witness.tid==tid) edit_packet_witness.tid=0;
    if (host_text_witness.tid==tid) host_text_witness.tid=0;
}


#include "gui-owner-modal.h"

static bool window_input_enabled(const struct window *w)
{
    if (modal_input_blocked(w)) return false;
    for (const struct window *p=w;p;p=p->parent) {
        if (p->shared->info.style.ws&(WS_DISABLED|WS_MINIMIZE)) return false;
        if (!(p->shared->info.style.ws&WS_CHILD)) return true;
    }
    return false;
}

#include "gui-scrollbar.h"
#include "gui-paint.h"

static void release_display_window(struct window *w)
{
    release_clipboard_window(w->handle);
    if (edit_packet_witness.hwnd==w->handle) revoke_removed_key(w->thread->id);
    if (host_text_witness.hwnd==w->handle) revoke_removed_key(w->thread->id);
    if (w->modal_owner || w->modal_child) modal_retire(w);
    struct thread_input *foreground=w->desktop->foreground_input;
    if (foreground && (foreground->shared->focus==w->handle ||
        (!foreground->shared->focus && foreground->shared->active==w->handle)))
        release_foreground_keys(w->desktop);
    while (!list_empty(&w->children)) {
        struct window *child=LIST_ENTRY(w->children.next,struct window,entry);
        if (w->in_destroy && child->thread!=w->thread && child->thread->state!=TERMINATED) {
            /* Keep the original owning thread responsible for its WndProc and DC. */
            set_parent_window(child,NULL);
            send_notify_message(child->handle,GUEST_DESTROY_ORPHAN_MESSAGE,0,0);
        } else release_display_window(child);
    }
    struct message *msg,*next;
    struct msg_queue *q=w->thread->queue;
    free_hotkeys(w->desktop,w->handle);
    struct timer *timer,*next_timer;
    LIST_FOR_EACH_ENTRY_SAFE(timer,next_timer,&q->pending_timers,struct timer,entry)
        if (timer->win==w->handle) free_timer(q,timer);
    LIST_FOR_EACH_ENTRY_SAFE(timer,next_timer,&q->expired_timers,struct timer,entry)
        if (timer->win==w->handle) free_timer(q,timer);
    LIST_FOR_EACH_ENTRY_SAFE(msg,next,&q->msg_list[POST_MESSAGE],struct message,entry)
        if (msg->win==w->handle) remove_queue_message(q,msg,POST_MESSAGE);
    struct thread_input *input=q->input;
    LIST_FOR_EACH_ENTRY_SAFE(msg,next,&input->msg_list,struct message,entry)
        if (msg->win==w->handle) {
            if (!msg->unique_id) msg->unique_id=get_unique_id();
            release_hardware_message(q,msg->unique_id);
        }
    SHARED_WRITE_BEGIN(input->shared,input_shm_t) {
        if (shared->focus==w->handle) shared->focus=0;
        if (shared->active==w->handle) {
            shared->active=0;
            transport_keys_changed();
        }
        if (shared->capture==w->handle) shared->capture=0;
        if (shared->caret==w->handle) set_caret_window(input,shared,0);
    } SHARED_WRITE_END;
    validate_whole_window(w);
    list_remove(&w->entry);
    free_user_handle(w->handle);
    release_class(w->class);
    if (w->parent) release_object(w->parent);
    release_object(w->desktop);
    w->thread->desktop_users--;
    release_object(w);
}
static void release_input_attachments(struct msg_queue *queue);
static void gui_thread_cleanup(struct thread *thread)
{
    if (thread->process->running_threads==1 && foreground_grantee==thread->process->id)
        foreground_grantee=0;
    release_thread_win_events(thread);
    if (guest_clipboard.open_thread==thread) close_guest_clipboard();
    user_handle_t handle=0;
    struct window *w;
    while ((w=next_user_handle(&handle,NTUSER_OBJ_WINDOW)))
        if (w->thread==thread) release_display_window(w);
    if (thread->queue) {
        release_input_attachments(thread->queue);
        release_object(thread->queue);
        thread->queue=NULL;
    }
}
/* Wine keeps the message-only tree under a second, invisible desktop
 * window. Both roots have a real HWND and neither has a GUI thread. */
static struct window *create_desktop_root(struct desktop *desktop,unsigned style)
{
    struct window *root=alloc_object(&window_ops);
    if (!root) return NULL;
    root->scrollbars=NULL;
    root->shared=alloc_shared_object(sizeof(window_shm_t));
    if (!root->shared || !(root->handle=alloc_user_handle(root,root->shared,NTUSER_OBJ_WINDOW))) {
        release_object(root);
        return NULL;
    }
    root->last_active=root->handle;
    root->shared->info.style.ws=style;
    root->parent=NULL;
    root->desktop=desktop;
    list_init(&root->children);
    list_init(&root->unlinked);
    return root;
}

static int start_display(void)
{
    if (display_desktop) return 1;
    struct desktop *desktop=alloc_object(&desktop_ops);
    if (!desktop) return 0;
    desktop->shared=alloc_shared_object(sizeof(*desktop->shared));
    if (!desktop->shared || !(desktop->top_window=create_desktop_root(desktop,WS_VISIBLE))) {
        free_shared_object(desktop->shared);
        release_object(desktop);
        return 0;
    }
    list_init(&desktop->hotkeys);
    desktop->shared->cursor.clip=(struct rectangle){-32768,-32768,32768,32768};
    display_desktop=desktop;
    return 1;
}

#include "gui-thread-input.h"
static struct rectangle requested_window_region[GUEST_WINDOW_REGION_LIMIT];
EXPORT("windowRegionBuffer") uintptr_t window_region_buffer(void) { return (uintptr_t)requested_window_region; }

EXPORT("getWindowRegion") unsigned get_guest_window_region(unsigned tid,unsigned hwnd)
{
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    current=get_ptid_entry(tid);
    if (!current || !w || !w->thread || w->handle!=hwnd || w->desktop!=display_desktop || w->in_destroy)
        return ERROR_INVALID_WINDOW_HANDLE;
    result[0]=0;
    if (!w->win_region) return 0;
    data_size_t bytes;
    clear_error();
    struct rectangle *rects=get_region_data(w->win_region,sizeof(requested_window_region),&bytes);
    if (!rects) return ERROR_NOT_ENOUGH_MEMORY;
    memcpy(requested_window_region,rects,bytes);
    free(rects);
    result[0]=bytes/sizeof(*rects);
    return 0;
}

EXPORT("setWindowRegion") unsigned set_guest_window_region(unsigned tid,unsigned hwnd,unsigned count,unsigned redraw)
{
    struct thread *thread=get_ptid_entry(tid);
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!thread || !w || !w->thread || w->desktop!=display_desktop || w->in_destroy)
        return ERROR_INVALID_WINDOW_HANDLE;
    if (w->thread!=thread) return ERROR_ACCESS_DENIED;
    if (count>GUEST_WINDOW_REGION_LIMIT) return ERROR_INVALID_PARAMETER;
    if (w->shared->info.style.ex&WS_EX_LAYOUTRTL) return ERROR_NOT_SUPPORTED;
    current=thread;
    clear_error();
    struct region *region=count ?
        create_region_from_req_data(requested_window_region,count*sizeof(*requested_window_region)) : NULL;
    if (count && !region) return get_error()==STATUS_INVALID_PARAMETER ? ERROR_INVALID_PARAMETER : ERROR_NOT_ENOUGH_MEMORY;
    if (w->win_region) free_region(w->win_region);
    w->win_region=region;
    if (redraw && is_visible(w)) {
        struct region *update=create_empty_region();
        if (update) {
            set_region_rect(update,&w->client_rect);
            set_update_region(w,update);
            w->erase_background=true;
        }
    }
    return 0;
}
/* Registered clipboard formats use Wine's shared USER atom namespace.
 * Retain one reference per name until the guest desktop session ends, not
 * one per call or process. Class registration can use the same atom. */
_Static_assert(GUEST_USER_ATOM_NAME_MAX==MAX_ATOM_LEN,"Wine USER atom name length");
static WCHAR user_atom_name[MAX_ATOM_LEN+1];
static unsigned char retained_user_atoms[ARRAY_SIZE(atoms.atoms)/8];
EXPORT("userAtomNameBuffer") WCHAR *user_atom_name_buffer(void) { return user_atom_name; }
#include "gui-desktop.h"
/* Window properties share Wine's global table. Process-local string atoms
 * have an independent lifetime and namespace, even for identical strings. */
struct local_atoms {
    struct local_atoms *next;
    struct process *owner;
    struct atom_table table;
};
static struct local_atoms *local_tables;

void free_process_user_handles(struct process *process)
{
    struct local_atoms **link=&local_tables;
    while (*link && (*link)->owner!=process) link=&(*link)->next;
    if (!*link) return;
    struct local_atoms *entry=*link;
    *link=entry->next;
    for (int i=1;i<entry->table.count;i++) free(entry->table.atoms[i]);
    free(entry);
}

EXPORT("processAtom") unsigned process_atom(unsigned tid,unsigned op,unsigned local,unsigned value)
{
    current=get_ptid_entry(tid);
    result[0]=0;
    if (!current || (op!=GUI_ADD_ATOM && op!=GUI_FIND_ATOM && op!=GUI_DELETE_ATOM))
        return STATUS_INVALID_PARAMETER;
    if (op!=GUI_DELETE_ATOM && value>MAX_ATOM_LEN) return STATUS_INVALID_PARAMETER;
    clear_error();
    struct atom_table *table=get_global_atom_table();
    if (local) {
        struct local_atoms *entry=local_tables;
        while (entry && entry->owner!=current->process) entry=entry->next;
        if (!entry) {
            entry=mem_alloc(sizeof(*entry));
            if (!entry) return STATUS_NO_MEMORY;
            entry->owner=current->process;
            entry->table.count=1;
            entry->next=local_tables;
            local_tables=entry;
        }
        table=&entry->table;
    }
    if (op==GUI_DELETE_ATOM) delete_atom(table,value,0);
    else {
        struct unicode_str name={user_atom_name,value*sizeof(WCHAR)};
        result[0]=op==GUI_ADD_ATOM ? add_atom(table,name) : find_atom(table,name);
    }
    return get_error();
}
EXPORT("registerUserAtom") unsigned register_user_atom(unsigned tid,unsigned chars)
{
    current=get_ptid_entry(tid);
    result[0]=0;
    if (!current || !chars || chars>MAX_ATOM_LEN) return STATUS_INVALID_PARAMETER;
    for (unsigned i=0;i<chars;i++) if (!user_atom_name[i]) return STATUS_INVALID_PARAMETER;
    struct unicode_str str={user_atom_name,chars*sizeof(WCHAR)};
    clear_error();
    atom_t atom=find_atom(&atoms,str);
    if (atom<MIN_STR_ATOM && atom) return STATUS_INVALID_PARAMETER; /* integer handled by client */
    if (!atom) {
        clear_error();
        atom=add_atom(&atoms,str);
        if (!atom) return get_error();
        const unsigned slot=atom-MIN_STR_ATOM;
        retained_user_atoms[slot/8] |= 1u<<(slot%8);
    } else {
        const unsigned slot=atom-MIN_STR_ATOM;
        if (!(retained_user_atoms[slot/8] & (1u<<(slot%8)))) {
            if (!grab_atom(&atoms,atom)) return get_error();
            retained_user_atoms[slot/8] |= 1u<<(slot%8);
        }
    }
    result[0]=atom;
    return 0;
}
EXPORT("getUserAtomName") unsigned get_user_atom_name(unsigned tid,unsigned atom)
{
    current=get_ptid_entry(tid);
    result[0]=0;
    if (!current || atom<MIN_STR_ATOM || atom>0xffff) return STATUS_INVALID_PARAMETER;
    clear_error();
    struct atom_entry *entry=get_atom_entry(&atoms,atom);
    if (!entry) return get_error();
    unsigned chars=entry->len/sizeof(WCHAR);
    memcpy(user_atom_name,entry->str,entry->len);
    user_atom_name[chars]=0;
    result[0]=chars;
    return 0;
}

/* The class belongs to this live HWND, not just to the same numeric atom:
 * different process classes may deliberately spell an equivalent atom
 * differently, and versioned class names have an explicit base offset. */
EXPORT("getWindowClassName") unsigned get_window_class_name(unsigned tid,user_handle_t hwnd)
{
    current=get_ptid_entry(tid);
    result[0]=0;
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!current || !w || !w->thread || w->desktop!=display_desktop || !w->class)
        return STATUS_INVALID_HANDLE;
    const class_shm_t *shared=w->class->shared;
    unsigned bytes=shared->name_len, offset=shared->name_offset;
    if (bytes%sizeof(WCHAR) || bytes>sizeof(shared->name) || offset>=bytes/sizeof(WCHAR))
        return STATUS_NOT_SUPPORTED;
    unsigned chars=bytes/sizeof(WCHAR)-offset;
    memcpy(user_atom_name,(const WCHAR *)shared->name+offset,chars*sizeof(WCHAR));
    user_atom_name[chars]=0;
    result[0]=chars;
    return 0;
}

/* Fixed request staging is safe on the single server worker. No guest address
 * is dereferenced on the server. Only the client receives its wndproc back. */
static struct { struct class_info info; WCHAR name[MAX_ATOM_LEN]; } class_request;
static WCHAR caption_buffer[GUEST_WINDOW_CAPTION_MAX+1];
EXPORT("windowCaptionBuffer") WCHAR *window_caption_buffer(void) { return caption_buffer; }

EXPORT("getWindowCaption") unsigned get_window_caption(unsigned tid,user_handle_t hwnd,unsigned capacity)
{
    current=get_ptid_entry(tid);
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!current || !w || !w->thread || w->desktop!=display_desktop) return STATUS_INVALID_HANDLE;
    if (capacity>GUEST_WINDOW_CAPTION_MAX+1) return STATUS_INVALID_PARAMETER;
    const unsigned length=w->text_len/sizeof(WCHAR);
    const unsigned copied=capacity ? min(length,capacity-1) : 0;
    if (capacity) {
        if (copied) memcpy(caption_buffer,w->text,copied*sizeof(WCHAR));
        caption_buffer[copied]=0;
    }
    result[0]=capacity ? copied : length;
    return STATUS_SUCCESS;
}

EXPORT("setWindowCaption") unsigned set_window_caption(unsigned tid,user_handle_t hwnd,unsigned length)
{
    current=get_ptid_entry(tid);
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!current || !w || !w->thread || w->desktop!=display_desktop) return STATUS_INVALID_HANDLE;
    if (w->thread!=current) return STATUS_ACCESS_DENIED;
    if (length>GUEST_WINDOW_CAPTION_MAX) return STATUS_INVALID_PARAMETER;
    void *saved_data=current->req_data;
    const unsigned saved_size=current->req.request_header.request_size;
    current->req_data=caption_buffer;
    current->req.request_header.request_size=length*sizeof(WCHAR);
    clear_error();
    req_set_window_text(&(struct set_window_text_request){.handle=hwnd},NULL);
    current->req_data=saved_data;
    current->req.request_header.request_size=saved_size;
    return get_error();
}
/* Keep raw procedures private to the exact owning GUI thread. The
 * process Worker validated the executable mapping; the server never dereferences
 * the address. An in-destroy HWND remains usable for its WM_NCDESTROY handler
 * to restore the original procedure until it actually leaves the USER table. */
EXPORT("windowProcedure") unsigned window_procedure(unsigned tid,user_handle_t hwnd,unsigned action,
                                                       uint64_t candidate)
{
    current=get_ptid_entry(tid);
    result[0]=result[1]=0;
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!current || !w || w->handle!=hwnd || !w->thread || w->desktop!=display_desktop)
        return STATUS_INVALID_HANDLE;
    if (w->thread->process!=current->process) return STATUS_ACCESS_DENIED;
    const bool change_class=action==WINDOW_PROCEDURE_CLASS_W || action==WINDOW_PROCEDURE_CLASS_A;
    if (action>WINDOW_PROCEDURE_CLASS_A || candidate>=(UINT64_C(1)<<47) ||
        (!!candidate!=(action!=WINDOW_PROCEDURE_GET))) return STATUS_INVALID_PARAMETER;
    if (!change_class && (w->thread!=current || w->shared->ansi)) return STATUS_NOT_SUPPORTED;
    if (change_class && !w->class) return STATUS_INVALID_HANDLE;
    const uint64_t old=change_class ? w->class->shared->info.wndproc : w->shared->info.wndproc;
    if (!old) return STATUS_INVALID_HANDLE;
    /* Wine set_class_info changes the initial procedure for future
     * windows. Existing HWNDs keep their own procedure and subclass chain. */
    if (change_class) {
        SHARED_WRITE_BEGIN(w->class->shared,class_shm_t) {
            shared->info.wndproc=candidate;
            w->class->ansi=action==WINDOW_PROCEDURE_CLASS_A;
        } SHARED_WRITE_END;
    } else if (action==WINDOW_PROCEDURE_SWAP) {
        w->ansi_control=false;
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
            shared->info.wndproc=candidate;
        } SHARED_WRITE_END;
    }
    result[0]=(uint32_t)old;
    result[1]=(uint32_t)(old>>32);
    return STATUS_SUCCESS;
}
/* Wine set_window_info stores GWLP_USERDATA in the shared window, not
 * in the property atom table or in per-thread callback state. */
EXPORT("windowUserData") unsigned window_user_data(unsigned tid,user_handle_t hwnd,unsigned write,uint64_t data)
{
    current=get_ptid_entry(tid);
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!current || !w || w->handle!=hwnd || !w->thread || w->desktop!=display_desktop)
        return STATUS_INVALID_HANDLE;
    if (w->thread->process!=current->process) return STATUS_ACCESS_DENIED;
    if (write>1 || (!write && data)) return STATUS_INVALID_PARAMETER;
    uint64_t old=w->shared->info.user_data;
    if (write) {
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
            shared->info.user_data=data;
        } SHARED_WRITE_END;
    }
    result[0]=(uint32_t)old;
    result[1]=(uint32_t)(old>>32);
    return STATUS_SUCCESS;
}
static WCHAR window_property_name[MAX_ATOM_LEN];
EXPORT("windowPropertyNameBuffer") WCHAR *window_property_name_buffer(void) { return window_property_name; }

EXPORT("windowProperty") unsigned window_property(unsigned tid,user_handle_t hwnd,unsigned op,
                                                   unsigned atom,unsigned length,uint64_t value)
{
    current=get_ptid_entry(tid);
    result[0]=result[1]=0;
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    /* Cookie data may be a guest pointer; don't expose it to another
     * process. Other threads of the same guest use the same Wine HWND. */
    if (!current || !w || !w->thread || w->desktop!=display_desktop) return STATUS_INVALID_HANDLE;
    if (w->thread->process!=current->process) return STATUS_ACCESS_DENIED;
    if (op>WINDOW_PROPERTY_REMOVE || atom>0xffff || length>MAX_ATOM_LEN ||
        ((!atom)==(!length)) || (op!=WINDOW_PROPERTY_SET && value)) return STATUS_INVALID_PARAMETER;
    for (unsigned i=0;i<length;i++) if (!window_property_name[i]) return STATUS_INVALID_PARAMETER;

    struct atom_table *table=get_global_atom_table();
    struct unicode_str name={window_property_name,length*sizeof(WCHAR)};
    clear_error();
    if (length) {
        atom=op==WINDOW_PROPERTY_SET ? add_atom(table,name) : find_atom(table,name);
        if (!atom) return get_error();
    } else if (atom>=MIN_STR_ATOM && !get_atom_entry(table,atom)) {
        /* An absent atom cannot add an unowned numeric alias. Reads of
         * missing atom-valued keys retain Wine's null/no-error behavior. */
        return op==WINDOW_PROPERTY_SET ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
    }

    if (op==WINDOW_PROPERTY_SET) {
        /* Hold a name reference for every named property, regardless of
         * whether the caller supplied its existing atom or the string. */
        set_property(w,atom,value,atom>=MIN_STR_ATOM ? PROP_TYPE_STRING : PROP_TYPE_ATOM);
        const unsigned status=get_error();
        if (length) release_atom(table,atom);
        return status;
    }
    const uint64_t found=op==WINDOW_PROPERTY_GET ? get_property(w,atom) : remove_property(w,atom);
    result[0]=(uint32_t)found;
    result[1]=(uint32_t)(found>>32);
    return get_error();
}

EXPORT("classNameBuffer") WCHAR *class_name_buffer(void) { return class_request.name; }
EXPORT("registerClass") unsigned register_class(unsigned tid,unsigned length,client_ptr_t proc,unsigned ansi,unsigned extra)
{
    current=get_ptid_entry(tid);
    if (!current || !proc || !length || length>MAX_ATOM_LEN || (extra && (ansi || extra!=MODELESS_DIALOG_EXTRA))) return 0;
    class_request.info=(struct class_info){.wndproc=proc,.win_extra=extra};
    struct create_class_reply reply={0};
    current->req_data=&class_request;
    current->req.request_header.request_size=sizeof(class_request.info)+length*sizeof(WCHAR);
    clear_error();
    req_create_class(&(struct create_class_request){.ansi=!!ansi},&reply);
    current->req_data=NULL;
    current->req.request_header.request_size=0;
    return reply.atom;
}
EXPORT("unregisterClass") unsigned unregister_class(unsigned tid,unsigned atom)
{
    current=get_ptid_entry(tid);
    if (!current || !atom || atom>0xffff) return 1411;
    struct destroy_class_reply reply={0};
    clear_error();
    req_destroy_class(&(struct destroy_class_request){.atom=atom},&reply);
    return get_error();
}
_Static_assert(GUEST_DPI_UNAWARE_CONTEXT==NTUSER_DPI_UNAWARE,"Wine unaware DPI context ABI");
static unsigned thread_dpi_context(const struct thread *thread)
{
    unsigned context=thread->guest_dpi_context;
    if (!context) context=((struct guest_process *)thread->process)->dpi_context;
    return context ? context : GUEST_DPI_UNAWARE_CONTEXT;
}

/* The process context can be selected once. An explicit thread override
 * continues to take precedence until that thread restores the process marker. */
EXPORT("processDpiContext") unsigned guest_process_dpi_context(unsigned tid,unsigned context)
{
    struct thread *thread=get_ptid_entry(tid);
    if (!thread) return 0;
    struct guest_process *process=(struct guest_process *)thread->process;
    if (context) {
        if (process->dpi_context) return 0;
        process->dpi_context=context;
    }
    return process->dpi_context ? process->dpi_context : GUEST_DPI_UNAWARE_CONTEXT;
}

/* Wine win32u/sysparams.c remembers an override per thread and returns a
 * process marker when saving the inherited context for later restoration. */
EXPORT("threadDpiContext") unsigned guest_thread_dpi_context(unsigned tid,unsigned context)
{
    struct thread *thread=get_ptid_entry(tid);
    if (!thread) return 0;
    const unsigned previous=thread_dpi_context(thread);
    if (!context) return previous;
    const unsigned mode=context&~NTUSER_DPI_CONTEXT_FLAG_PROCESS;
    const unsigned system=MAKE_NTUSER_DPI_CONTEXT(DPI_AWARENESS_SYSTEM_AWARE,1,GUEST_DESKTOP_DPI,0);
    if (mode!=NTUSER_DPI_UNAWARE && mode!=system &&
        mode!=NTUSER_DPI_PER_MONITOR_AWARE && mode!=NTUSER_DPI_PER_MONITOR_AWARE_V2 &&
        mode!=NTUSER_DPI_PER_UNAWARE_GDISCALED) return 0;
    const unsigned saved=previous|(thread->guest_dpi_context ? 0 : NTUSER_DPI_CONTEXT_FLAG_PROCESS);
    thread->guest_dpi_context=(context&NTUSER_DPI_CONTEXT_FLAG_PROCESS) ? 0 : context;
    return saved;
}

EXPORT("openWindow") unsigned open_window(unsigned tid,unsigned width,unsigned height,unsigned length,atom_t atom,unsigned style,unsigned ex,user_handle_t owner,int x,int y)
{
    current=get_ptid_entry(tid);
    if (!current || width>USHRT_MAX || height>USHRT_MAX || length>MAX_ATOM_LEN || !start_display()) return 0;
    user_handle_t parent=0;
    if (owner==(user_handle_t)-3) { /* HWND_MESSAGE */
        if (!display_desktop->msg_window &&
            !(display_desktop->msg_window=create_desktop_root(display_desktop,0))) return 0;
        parent=display_desktop->msg_window->handle;
        owner=0;
    }
    struct { struct window_info info; WCHAR name[MAX_ATOM_LEN]; } data={0};
    data.info.style=(struct window_style){.ws=style,.ex=ex};
    memcpy(data.name,class_request.name,length*sizeof(WCHAR));
    current->req_data=&data;
    current->req.request_header.request_size=sizeof(data.info)+length*sizeof(WCHAR);
    struct create_window_reply reply={0};
    clear_error();
    req_create_window(&(struct create_window_request){.atom=atom,.owner=owner,.parent=parent,
        .dpi_context=thread_dpi_context(current),.dpi=GUEST_DESKTOP_DPI,.scale={1,1}},&reply);
    current->req_data=NULL;
    current->req.request_header.request_size=0;
    struct window *w=get_user_object(reply.handle,NTUSER_OBJ_WINDOW);
    if (!w) return 0;
    w->client_rect=w->surface_rect=w->window_rect=w->visible_rect=(struct rectangle){0,0,width,height};
    /* The virtual desktop's default location is its origin. Browser shell
     * presentation can center those windows without inventing guest coords. */
    if (x==INT_MIN || x==0x8000) x=y=0;
    x=max(SHRT_MIN,min(x,SHRT_MAX));
    y=max(SHRT_MIN,min(y,SHRT_MAX));
    w->window_rect = (struct rectangle){x, y, x + (int)width, y + (int)height};
    w->has_surface_geometry=true;
    link_window(w,WINPTR_TOP);
    return w->handle;
}
/* Windows permits 50 windows on a path below the desktop, including
 * the top-level window. SetParent counts the entire moved subtree. */
#define MAX_WINDOW_DEPTH 50
static bool fits_window_depth(struct window *w,unsigned ancestors)
{
    if (ancestors>=MAX_WINDOW_DEPTH) return false;
    struct window *child;
    LIST_FOR_EACH_ENTRY(child,&w->children,struct window,entry)
        if (!fits_window_depth(child,ancestors+1)) return false;
    return true;
}

/* Ordinary canvas-backed child windows use the server's parent relation
 * and store hMenu as a control ID. The compact renderer owns only the
 * undecorated client surface. */
EXPORT("openChildWindow") unsigned open_child_window(unsigned tid,user_handle_t parent,
    unsigned width,unsigned height,unsigned length,atom_t atom,unsigned style,unsigned ex,
    uint64_t id,int x,int y)
{
    current=get_ptid_entry(tid);
    struct window *p=get_user_object(parent,NTUSER_OBJ_WINDOW);
    result[0]=0;
    const unsigned allowed=WS_CHILD|WS_VISIBLE|WS_DISABLED|WS_TABSTOP|WS_GROUP|WS_BORDER|WS_VSCROLL|WS_HSCROLL|
        WS_CLIPSIBLINGS|WS_CLIPCHILDREN|0xffff;
    if (!current || !display_desktop || !p || p->handle!=parent || !(style&WS_CHILD) ||
        (style&~allowed) || (ex&~(WS_EX_NOPARENTNOTIFY|WS_EX_CONTROLPARENT|WS_EX_CLIENTEDGE|WS_EX_TOOLWINDOW|
                                  WS_EX_LAYOUTRTL|WS_EX_NOINHERITLAYOUT|WS_EX_NOREDIRECTIONBITMAP|
                                  WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOPMOST|WS_EX_STATICEDGE)) ||
        width>USHRT_MAX || height>USHRT_MAX || length>MAX_ATOM_LEN ||
        x<SHRT_MIN || y<SHRT_MIN || x>SHRT_MAX || y>SHRT_MAX)
        return 0;
    unsigned depth=0;
    for (struct window *w=p; w!=display_desktop->top_window; w=w->parent) {
        if (!w || w->thread!=current || w->in_destroy ||
            !w->has_surface_geometry || !w->frame_recorded) return 0;
        if (++depth>=MAX_WINDOW_DEPTH) { result[0]=ERROR_INVALID_PARAMETER; return 0; }
    }
    struct {struct window_info info; WCHAR name[MAX_ATOM_LEN];} data={0};
    data.info.style=(struct window_style){.ws=style,.ex=ex};
    data.info.id=id;
    memcpy(data.name,class_request.name,length*sizeof(WCHAR));
    current->req_data=&data;
    current->req.request_header.request_size=sizeof(data.info)+length*sizeof(WCHAR);
    struct create_window_reply reply={0};
    clear_error();
    req_create_window(&(struct create_window_request){.atom=atom,.parent=parent,
        .dpi_context=thread_dpi_context(current),.dpi=GUEST_DESKTOP_DPI,.scale={1,1}},&reply);
    current->req_data=NULL;
    current->req.request_header.request_size=0;
    struct window *w=get_user_object(reply.handle,NTUSER_OBJ_WINDOW);
    if (!w) return 0;
    if (w->parent!=p || w->thread!=current || w->shared->ansi || w->shared->extra_size) {
        release_display_window(w);
        return 0;
    }
    w->client_rect=w->surface_rect=w->visible_rect=(struct rectangle){0,0,width,height};
    w->window_rect=(struct rectangle){x,y,x+(int)width,y+(int)height};
    w->has_surface_geometry=true;
    /* A newly created child goes below its siblings even with WS_EX_TOPMOST.
     * Windows keeps that bit on the child. Wine's HWND_BOTTOM positioning
     * clears it, so restore it for this initial link only. */
    link_window(w,WINPTR_BOTTOM);
    if (ex&WS_EX_TOPMOST) {
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
            shared->info.style.ex|=WS_EX_TOPMOST;
        } SHARED_WRITE_END;
    }
    /* The desktop has an HWND but no parent canvas. Use the same display
     * parent as SetParent(child, NULL), preserving the Wine window tree. */
    result[0]=p==display_desktop->top_window ? 0 : parent;
    return w->handle;
}

/* Explicit diagnostic child: same owner for all client ancestors, no
 * DPI mixing, popup ownership, or sibling restacking. */
EXPORT("openVisibleChildFixture") unsigned open_visible_child_fixture(unsigned tid,user_handle_t parent,
    unsigned width,unsigned height,unsigned length,atom_t atom,unsigned style,uint64_t id,int x,int y,
    atom_t updown_atom,atom_t modeless_atom,atom_t template_parent_atom,atom_t multiline_edit_atom)
{
    current=get_ptid_entry(tid);
    struct window *p=get_user_object(parent,NTUSER_OBJ_WINDOW);
    if (!current || !p || p->handle!=parent || !(style&WS_CHILD) ||
        (style&~(WS_CHILD|WS_VISIBLE|(updown_atom?0x40:0)|(template_parent_atom?WS_TABSTOP:0)|
                 (multiline_edit_atom?ES_MULTILINE:0))) ||
        (!!(style&ES_MULTILINE)!=!!multiline_edit_atom) ||
        (multiline_edit_atom && (multiline_edit_atom!=atom || updown_atom ||
                                 modeless_atom || template_parent_atom)) ||
        (template_parent_atom && (p->atom!=template_parent_atom || modeless_atom ||
          p->shared->extra_size!=MODELESS_DIALOG_EXTRA || modal_input_blocked(p) ||
          (p->shared->info.style.ws&WS_DISABLED) || style!=(WS_CHILD|WS_VISIBLE|WS_TABSTOP) || !id || id>=0xffff)) ||
        (!!(style&0x40)!=!!updown_atom) || (modeless_atom && (modeless_atom!=atom || updown_atom ||
                                                          modal_input_blocked(p) || (p->shared->info.style.ws&WS_DISABLED))) ||
        !width || !height || width>4096 || height>4096 ||
        length>MAX_ATOM_LEN || x<-32768 || x>32767 || y<-32768 || y>32767)
        return 0;
    unsigned depth=0;
    for (struct window *w=p; w!=display_desktop->top_window; w=w->parent) {
        if (!w || ++depth>8 || w->thread!=current || w->in_destroy || !w->has_surface_geometry ||
            !w->frame_recorded || w->shared->ansi) return 0;
        if (w->frame_left || w->frame_top || w->frame_right || w->frame_bottom) {
            /* Only the attested, visible multiline Edit may sit immediately
             * in a simple captioned top-level parent's actual client area. */
            if (!multiline_edit_atom || style!=(WS_CHILD|WS_VISIBLE|ES_MULTILINE) ||
                w!=p || w->parent!=display_desktop->top_window || w->owner ||
                w->shared->info.style.ws!=(WS_POPUP|WS_VISIBLE|WS_CAPTION|WS_SYSMENU) ||
                w->shared->info.style.ex || w->frame_top!=GUEST_FIXED_CAPTION ||
                w->frame_left || w->frame_right || w->frame_bottom) return 0;
        }
    }
    struct {struct window_info info; WCHAR name[MAX_ATOM_LEN];} data={0};
    data.info.style=(struct window_style){.ws=style,.ex=template_parent_atom ? WS_EX_NOPARENTNOTIFY : 0};
    data.info.id=id;
    memcpy(data.name,class_request.name,length*sizeof(WCHAR));
    current->req_data=&data;
    current->req.request_header.request_size=sizeof(data.info)+length*sizeof(WCHAR);
    struct create_window_reply reply={0};
    clear_error();
    req_create_window(&(struct create_window_request){.atom=atom,.parent=parent,
        .dpi_context=thread_dpi_context(current),.dpi=GUEST_DESKTOP_DPI,.scale={1,1}},&reply);
    current->req_data=NULL;
    current->req.request_header.request_size=0;
    struct window *w=get_user_object(reply.handle,NTUSER_OBJ_WINDOW);
    if (!w) return 0;
    if (w->parent!=p || w->thread!=current || w->shared->ansi || (updown_atom && w->atom!=updown_atom) ||
        (multiline_edit_atom && w->atom!=multiline_edit_atom) ||
        (modeless_atom && (w->atom!=modeless_atom || w->shared->extra_size!=MODELESS_DIALOG_EXTRA))) {
        release_display_window(w);
        return 0;
    }
    w->client_rect=w->surface_rect=w->visible_rect=(struct rectangle){0,0,width,height};
    w->window_rect=(struct rectangle){x,y,x+(int)width,y+(int)height};
    w->has_surface_geometry=true;
    /* NtUserCreateWindowEx inserts WS_CHILD below existing siblings. */
    link_window(w,(style&WS_CHILD) ? WINPTR_BOTTOM : WINPTR_TOP);
    return w->handle;
}

/* Scoped to canvas-backed owned undecorated child chains. As in the
 * existing compact child path, rectangles are parent-client relative;
 * the client, visible raster and surface rectangles are child local. */
static struct window *child_position_target(unsigned tid,unsigned hwnd)
{
    current=get_ptid_entry(tid);
    struct window *target=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!current || !display_desktop || !target || target->handle!=hwnd ||
        !(target->shared->info.style.ws&WS_CHILD) || !target->parent ||
        target->parent==display_desktop->top_window || modal_input_blocked(target)) return NULL;
    struct window *w=target;
    for (unsigned depth=0; w && w!=display_desktop->top_window && depth<10; ++depth,w=w->parent) {
        if (w->desktop!=display_desktop || w->thread!=current || w->in_destroy || w->shared->ansi ||
            !w->has_surface_geometry || !w->frame_recorded || w->frame_left || w->frame_top ||
            w->frame_right || w->frame_bottom || w->shared->info.style.ex ||
            (w->shared->info.style.ws&(WS_VISIBLE|WS_DISABLED|WS_MINIMIZE|WS_BORDER))!=WS_VISIBLE)
            return NULL;
    }
    return w==display_desktop->top_window ? target : NULL;
}

/* A helper can keep its own child HWND and DC while its parent process
 * hosts that window. Neither side gains the other's window procedure. */
static bool can_host_child(const struct window *parent,const struct window *child)
{
    return parent->thread && !parent->in_destroy &&
        (parent->thread->process==child->thread->process ||
         parent->thread->process->id==child->thread->process->parent_id);
}

EXPORT("windowPosition") int window_position(unsigned tid,unsigned hwnd,unsigned action,
                                              int x,int y,int width,int height,
                                              int left,int top,int right,int bottom)
{
    current=get_ptid_entry(tid);
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!current || !display_desktop || !w || w->thread!=current || w->handle!=hwnd ||
        !w->parent || !w->frame_recorded || !w->has_surface_geometry ||
        w->in_destroy || w->dwm_cloaked || w->shared->ansi || modal_input_blocked(w) ||
        (w->shared->info.style.ws&WS_MINIMIZE) ||
        ((w->shared->info.style.ex&WS_EX_LAYERED) && !(w->shared->info.style.ws&WS_CHILD)) ||
        action>WINDOW_POSITION_COMMIT_BOTTOM) return 0;
    const bool frame=action==WINDOW_POSITION_VALIDATE_FRAME || action==WINDOW_POSITION_COMMIT_FRAME;
    const unsigned style=w->shared->info.style.ws;
    const bool top_only=action==WINDOW_POSITION_VALIDATE_TOP || action==WINDOW_POSITION_COMMIT_TOP;
    const bool bottom_only=action==WINDOW_POSITION_VALIDATE_BOTTOM || action==WINDOW_POSITION_COMMIT_BOTTOM;
    const bool show_top=action==WINDOW_POSITION_VALIDATE_SHOW_TOP ||
        action==WINDOW_POSITION_COMMIT_SHOW_TOP;
    const bool show_bottom=action==WINDOW_POSITION_VALIDATE_SHOW_BOTTOM ||
        action==WINDOW_POSITION_COMMIT_SHOW_BOTTOM;
    const bool hide_bottom=action==WINDOW_POSITION_VALIDATE_HIDE_BOTTOM ||
        action==WINDOW_POSITION_COMMIT_HIDE_BOTTOM;
    const bool reorder=top_only || bottom_only || hide_bottom || show_top || show_bottom;
    if (style&WS_CHILD) {
        if (w->parent!=display_desktop->top_window && !can_host_child(w->parent,w)) return 0;
        if (!frame && !reorder && action>WINDOW_POSITION_COMMIT) return 0;
    } else if (w->parent!=display_desktop->top_window) return 0;
    if (reorder && (!is_child(w) || !w->is_linked)) return 0;
    const bool maximize=action==WINDOW_POSITION_VALIDATE_MAXIMIZE || action==WINDOW_POSITION_MAXIMIZE;
    const bool restore=action==WINDOW_POSITION_VALIDATE_RESTORE || action==WINDOW_POSITION_RESTORE;
    if (restore!=!!(style&WS_MAXIMIZE) ||
        ((maximize || restore) && !(style&WS_MAXIMIZEBOX))) return 0;
    if (x<SHRT_MIN || x>SHRT_MAX || y<SHRT_MIN || y>SHRT_MAX ||
        width<0 || width>USHRT_MAX || height<0 || height>USHRT_MAX) return 0;
    if (!frame) {
        left=w->frame_left; top=w->frame_top; right=w->frame_right; bottom=w->frame_bottom;
    }
    /* Preserve a static edge when the client collapses to zero. All other
     * WM_NCCALCSIZE insets must fit inside the supplied outer rectangle. */
    const int edge=GUEST_CHILD_STATIC_EDGE(style,w->shared->info.style.ex);
    const bool narrow=edge && left==edge && right==edge && width<2*edge;
    const bool short_height=edge && top==edge && bottom==edge && height<2*edge;
    if ((!narrow && ((unsigned)left>(unsigned)width || (unsigned)right>(unsigned)width)) ||
        (!short_height && ((unsigned)top>(unsigned)height || (unsigned)bottom>(unsigned)height))) return 0;
    const int client_width=narrow ? 0 : width-left-right;
    const int client_height=short_height ? 0 : height-top-bottom;
    if (client_width<0 || client_width>USHRT_MAX || client_height<0 || client_height>USHRT_MAX) return 0;
    if (action==WINDOW_POSITION_COMMIT || action==WINDOW_POSITION_MAXIMIZE || action==WINDOW_POSITION_RESTORE ||
        action==WINDOW_POSITION_COMMIT_HIDE_BOTTOM || action==WINDOW_POSITION_COMMIT_SHOW_TOP ||
        action==WINDOW_POSITION_COMMIT_SHOW_BOTTOM || action==WINDOW_POSITION_COMMIT_FRAME ||
        action==WINDOW_POSITION_COMMIT_TOP || action==WINDOW_POSITION_COMMIT_BOTTOM) {
        if (frame) {
            w->frame_left=left; w->frame_top=top;
            w->frame_right=right; w->frame_bottom=bottom;
        }
        if (maximize) w->normal_placement=w->window_rect;
        w->window_rect=(struct rectangle){x,y,x+width,y+height};
        w->client_rect=w->surface_rect=w->visible_rect=(struct rectangle){0,0,client_width,client_height};
        if (top_only || bottom_only) {
            link_window(w,top_only ? WINPTR_TOP : WINPTR_BOTTOM);
        } else if (show_top || show_bottom) {
            link_window(w,show_top ? WINPTR_TOP : WINPTR_BOTTOM);
            SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
                shared->info.style.ws|=WS_VISIBLE;
            } SHARED_WRITE_END;
            if (!(style&WS_VISIBLE)) {
                w->erase_background=true;
                queue_win_event(hwnd,EVENT_OBJECT_SHOW,OBJID_WINDOW,0);
            }
        } else if (hide_bottom) {
            /* Like Wine's set_window_pos, update geometry and sibling order
             * before hiding and clearing the update region. */
            link_window(w,WINPTR_BOTTOM);
            SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
                shared->info.style.ws&=~WS_VISIBLE;
            } SHARED_WRITE_END;
            validate_whole_window(w);
            if (style&WS_VISIBLE) queue_win_event(hwnd,EVENT_OBJECT_HIDE,OBJID_WINDOW,0);
        } else if (maximize || restore) {
            SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
                shared->info.style.ws=maximize ? style|WS_MAXIMIZE : style&~WS_MAXIMIZE;
            } SHARED_WRITE_END;
        }
    }
    result[0]=x;
    result[1]=y;
    result[2]=client_width;
    result[3]=client_height;
    return 1;
}

EXPORT("childPositionFixture") unsigned child_position_fixture(unsigned tid,unsigned hwnd,unsigned action,
                                                           int x,int y,unsigned width,unsigned height)
{
    struct window *w=child_position_target(tid,hwnd);
    if (!w || action>CHILD_POSITION_COMMIT) return 0;
    if (action!=CHILD_POSITION_QUERY && (x<-32768 || x>32767 || y<-32768 || y>32767 ||
                                        !width || !height || width>4096 || height>4096)) return 0;
    if (action==CHILD_POSITION_COMMIT) {
        w->window_rect=(struct rectangle){x,y,x+(int)width,y+(int)height};
        w->client_rect=w->surface_rect=w->visible_rect=(struct rectangle){0,0,width,height};
    }
    result[0]=w->window_rect.left;
    result[1]=w->window_rect.top;
    result[2]=w->client_rect.right;
    result[3]=w->client_rect.bottom;
    return 1;
}

/* The class registered actual Win32 window-extra allocation. Guest
 * result/user values live in Wine's HWND shared object, not a parallel
 * global. Unaligned unrelated offsets and partial DLGPROC writes are
 * outside the diagnostic. No server dereference of a guest code/data VA. */
EXPORT("modelessDialogExtra") unsigned modeless_dialog_extra(unsigned tid,unsigned hwnd,unsigned atom,
                                                          unsigned action,unsigned offset,unsigned size,uint64_t value)
{
    current=get_ptid_entry(tid);
    result[0]=result[1]=0;
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!current || !display_desktop || !w || w->handle!=hwnd || !w->thread || w->desktop!=display_desktop)
        return ERROR_INVALID_WINDOW_HANDLE;
    if (w->thread!=current) return ERROR_ACCESS_DENIED;
    if (!atom || w->atom!=atom || w->shared->ansi || w->shared->extra_size!=MODELESS_DIALOG_EXTRA ||
        !w->parent || w->parent==display_desktop->top_window || w->parent->thread!=current ||
        !(w->shared->info.style.ws&WS_CHILD))
        return ERROR_INVALID_INDEX;
    if ((size!=4 && size!=8) || (offset!=MODELESS_DIALOG_RESULT && offset!=MODELESS_DIALOG_PROC &&
                                 offset!=MODELESS_DIALOG_USER))
        return ERROR_INVALID_INDEX;
    if (action==MODELESS_DIALOG_INSTALL || action==MODELESS_DIALOG_CALLBACK) {
        if (offset!=MODELESS_DIALOG_PROC || size!=8) return ERROR_INVALID_PARAMETER;
    } else if (action!=MODELESS_DIALOG_READ && action!=MODELESS_DIALOG_WRITE) return ERROR_INVALID_PARAMETER;
    if (action==MODELESS_DIALOG_WRITE && offset==MODELESS_DIALOG_PROC) return ERROR_NOT_SUPPORTED;

    uint64_t old=0;
    memcpy(&old,(const char *)w->shared->extra+offset,size);
    if (action==MODELESS_DIALOG_INSTALL) {
        if (w->in_destroy || old || !value || value>=(UINT64_C(1)<<47)) return ERROR_INVALID_PARAMETER;
    } else if (action==MODELESS_DIALOG_CALLBACK && !old) return ERROR_INVALID_FUNCTION;
    if (action==MODELESS_DIALOG_WRITE || action==MODELESS_DIALOG_INSTALL) {
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
            memcpy((char *)shared->extra+offset,&value,size);
        } SHARED_WRITE_END;
    }
    result[0]=(uint32_t)old;
    result[1]=(uint32_t)(old>>32);
    return 0;
}

static struct window *updown_fixture_child(unsigned hwnd,atom_t atom,struct thread *owner)
{
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    bool ansi=true;
    if (!w || w->handle!=hwnd || !atom || w->atom!=atom || !owner || w->thread!=owner ||
        w->desktop!=display_desktop || w->in_destroy || !w->parent || w->parent==display_desktop->top_window ||
        w->parent->thread!=owner || w->parent->in_destroy || w->shared->ansi ||
        (w->shared->info.style.ws&(WS_CHILD|0x40))!=(WS_CHILD|0x40))
        return NULL;
    const client_ptr_t registered=get_class_wndproc(w->class,&ansi);
    return registered && !ansi && w->shared->info.wndproc==registered ? w : NULL;
}

EXPORT("upDownFixtureSend") unsigned updown_fixture_send(unsigned tid,unsigned to,unsigned from,unsigned action,
                                                          uint64_t id,atom_t atom)
{
    current=get_ptid_entry(tid);
    result[0]=result[1]=0;
    const struct window *child=updown_fixture_child(from,atom,current);
    if (!child) return STATUS_INVALID_HANDLE;
    const struct window *target;
    if (action==UPDOWN_FIXTURE_SEND_SCALAR) {
        if (to!=from || id) return STATUS_INVALID_PARAMETER;
        target=child;
    } else if (action==UPDOWN_FIXTURE_SEND_NOTIFY || action==UPDOWN_FIXTURE_SEND_HSCROLL) {
        if (child->parent->handle!=to || child->parent->shared->ansi ||
            (action==UPDOWN_FIXTURE_SEND_NOTIFY ? child->shared->info.id!=id : !!id))
            return STATUS_INVALID_PARAMETER;
        target=child->parent;
    } else return STATUS_INVALID_PARAMETER;
    const client_ptr_t proc=target->shared->info.wndproc;
    if (!proc) return STATUS_INVALID_HANDLE;
    result[0]=(unsigned)proc;
    result[1]=(unsigned)(proc>>32);
    return STATUS_SUCCESS;
}

EXPORT("postWindowMessage") int display_post(unsigned tid,unsigned hwnd,unsigned msg,unsigned wp,unsigned lp)
{
    current=get_ptid_entry(tid);
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!current || !w || w->thread!=current) return 0;
    post_message(hwnd,msg,wp,lp);
    return 1;
}
/* Unlike the input hit-test helper, USER's IsWindowVisible checks the
 * WS_VISIBLE ancestry only. Minimized or occluded windows retain the bit. */
static int window_chain_visible(const struct window *win)
{
    for (; win; win=win->parent) {
        if (!is_visible(win)) return 0;
        if (win==display_desktop->top_window) return 1;
    }
    return 0;
}

static user_handle_t window_owner_handle(const struct window *win)
{
    /* The compact destroy path may leave an older owner generation. Never
     * turn a stale owner into a relation to an unrelated recycled HWND. */
    return get_user_object(win->owner,NTUSER_OBJ_WINDOW) ? win->owner : 0;
}

static struct window *parent_or_owner(const struct window *win)
{
    const unsigned style=win->shared->info.style.ws;
    if (style&WS_POPUP) return get_user_object(window_owner_handle(win),NTUSER_OBJ_WINDOW);
    if (style&WS_CHILD) return win->parent;
    return NULL;
}

static bool can_restore_activation(const struct window *w,const struct window *old)
{
    return w && w!=old && w->thread==old->thread && w->parent==old->parent &&
           w->frame_recorded && !w->in_destroy && !w->dwm_cloaked &&
           !(w->shared->info.style.ws&WS_CHILD) && !(w->shared->info.style.ex&WS_EX_NOACTIVATE) &&
           is_visible(w) && window_input_enabled(w);
}

/* A window shown with SW_SHOWNOACTIVATE can sit directly below the
 * closing frame without ever having had the keyboard. Prefer the popup
 * owner, then the most recently active surviving frame on this thread. */
static user_handle_t activation_target(struct window *old)
{
    if (old->parent!=display_desktop->top_window || old->thread!=current) return 0;
    if (old->shared->info.style.ws&WS_POPUP) {
        struct window *owner=parent_or_owner(old);
        if (can_restore_activation(owner,old)) return owner->handle;
    }
    struct window *w,*best=NULL;
    LIST_FOR_EACH_ENTRY(w,&old->parent->children,struct window,entry)
        if (w->activation_order && (!best || w->activation_order>best->activation_order) &&
            can_restore_activation(w,old)) best=w;
    return best ? best->handle : 0;
}

static unsigned query_window_relation(struct window *win,unsigned relation)
{
    struct window *related=NULL;
    const unsigned style=win->shared->info.style.ws;
    switch (relation) {
    case WINDOW_QUERY_PARENT:
        related=parent_or_owner(win);
        break;
    case WINDOW_QUERY_ANCESTOR_PARENT:
        related=win->parent; /* physical parent, not the popup owner */
        break;
    case WINDOW_QUERY_ANCESTOR_ROOT:
        while (win->parent && !is_desktop_window(win->parent)) win=win->parent;
        related=win;
        break;
    case WINDOW_QUERY_ANCESTOR_ROOT_OWNER: {
        if (is_desktop_window(win)) return 0;
        /* Follow Wine GetParent’s parent-or-owner chain. Detect cycles
         * across the two edge kinds even though each is managed separately. */
        struct window *fast=win;
        while ((related=parent_or_owner(win))) {
            win=related;
            if (fast) fast=parent_or_owner(fast);
            if (fast) fast=parent_or_owner(fast);
            if (fast==win) {
                result[0]=87;
                return 0;
            }
        }
        related=win;
        break;
    }
    case WINDOW_QUERY_LAST_ACTIVE_POPUP:
        return get_user_object(win->last_active,NTUSER_OBJ_WINDOW) ? win->last_active : win->handle;
    case WINDOW_QUERY_ACTIVATION_TARGET:
        return activation_target(win);
    case WINDOW_QUERY_VISIBLE:
        return window_chain_visible(win);
    case WINDOW_QUERY_ENABLED:
        return !(style & WS_DISABLED);
    case GW_OWNER:
        return window_owner_handle(win);
    case GW_HWNDFIRST:
        if (win->parent) related=get_first_child(win->parent);
        break;
    case GW_HWNDLAST:
        if (win->parent) related=get_last_child(win->parent);
        break;
    case GW_HWNDNEXT:
        if (win->parent && win->is_linked) related=get_next_window(win);
        break;
    case GW_HWNDPREV:
        if (win->parent && win->is_linked) related=get_prev_window(win);
        break;
    case GW_CHILD:
        related=get_first_child(win);
        break;
    case GW_ENABLEDPOPUP:
        if (win->parent!=display_desktop->top_window) break;
        LIST_FOR_EACH_ENTRY(related,&win->parent->children,struct window,entry)
            if (related->owner==win->handle && is_visible(related) &&
                !(related->shared->info.style.ws & WS_DISABLED)) return related->handle;
        return 0;
    default:
        result[0]=87; /* ERROR_INVALID_PARAMETER */
        return 0;
    }
    return related ? related->handle : 0;
}

/* One snapshot from the Wine queue in the server worker. Keep the wire
 * handles 32-bit; the guest core expands them to AMD64 GUITHREADINFO. */
static unsigned gui_thread_info[GUEST_GUI_THREAD_INFO_WORDS];
EXPORT("guiThreadInfoBuffer") unsigned *gui_thread_info_buffer(void) { return gui_thread_info; }
EXPORT("queryGuiThreadInfo") unsigned query_gui_thread_info(unsigned caller,unsigned target)
{
    struct object *origin=get_ptid_entry(caller);
    if (!origin || origin->ops!=&thread_ops) return STATUS_INVALID_HANDLE;
    current=(struct thread *)origin;
    memset(gui_thread_info,0,sizeof(gui_thread_info));
    const struct thread_input *input;
    if (!target) input=display_desktop ? display_desktop->foreground_input : NULL;
    else {
        struct object *object=get_ptid_entry(target);
        struct thread *thread=object && object->ops==&thread_ops ? (struct thread *)object : NULL;
        input=thread && thread->queue ? thread->queue->input : NULL;
    }
    /* This desktop keeps all its queues exclusively in this Wine server.
     * A missing queue yields empty info, as in pinned Wine. */
    if (!input || input->desktop!=display_desktop) return STATUS_SUCCESS;
    const input_shm_t *shared=input->shared;
    const user_handle_t capture=shared->capture, menu=shared->menu_owner;
    const user_handle_t move=shared->move_size, caret=shared->caret;
    gui_thread_info[0]=(menu ? GUI_INMENUMODE : 0) | (move ? GUI_INMOVESIZE : 0) |
                       (caret ? GUI_CARETBLINKING : 0);
    gui_thread_info[1]=shared->active;
    gui_thread_info[2]=shared->focus;
    gui_thread_info[3]=capture;
    gui_thread_info[4]=menu;
    gui_thread_info[5]=move;
    gui_thread_info[6]=caret;
    gui_thread_info[7]=shared->caret_rect.left;
    gui_thread_info[8]=shared->caret_rect.top;
    gui_thread_info[9]=shared->caret_rect.right;
    gui_thread_info[10]=shared->caret_rect.bottom;
    return STATUS_SUCCESS;
}

/* Focus callbacks and activation have to run on the guest GUI thread.
 * Return the ancestor when activation is required. The second request
 * repeats validation because the callbacks can change the window tree. */
static int change_guest_focus(unsigned hwnd,unsigned action)
{
    result[0]=result[1]=result[2]=result[3]=0;
    if (!current) { result[0]=1400; return 1; }
    struct thread_input *input=current->queue ? current->queue->input : NULL;
    struct window *win=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (action==FOCUS_NOTIFY_PREVIOUS || action==FOCUS_NOTIFY_CURRENT) {
        if (!win || win->thread!=current || win->desktop!=display_desktop ||
            !input || (action==FOCUS_NOTIFY_CURRENT && input->shared->focus!=hwnd))
            return 0;
        result[0]=(unsigned)win->shared->info.wndproc;
        result[1]=(unsigned)(win->shared->info.wndproc>>32);
        return 1;
    }
    if (action!=FOCUS_COMMIT) { result[0]=87; return 1; }
    const user_handle_t previous=input ? input->shared->focus : 0;
    if (hwnd) {
        if (!win || !win->thread || win->desktop!=display_desktop) {
            result[0]=1400;
            return 1;
        }
        if (!input || win->thread!=current) {
            result[0]=5;
            return 1;
        }
        if (previous!=hwnd) {
            struct window *top=win;
            for (;;) {
                const unsigned style=top->shared->info.style.ws;
                if (style & (WS_DISABLED|WS_MINIMIZE)) return 1;
                if (!(style&WS_CHILD)) break;
                if (!top->parent || top->parent==display_desktop->top_window) return 1;
                top=top->parent;
            }
            if (input->shared->active!=top->handle) {
                result[3]=top->handle;
                return 1;
            }
        }
    }
    const struct window *old=get_user_object(previous,NTUSER_OBJ_WINDOW);
    if (old && old->thread!=current) { result[0]=5; return 1; }
    if (previous!=hwnd) {
        revoke_removed_key(current->id);
        struct set_focus_window_reply reply={0};
        clear_error();
        req_set_focus_window(&(struct set_focus_window_request){.handle=hwnd},&reply);
        if (get_error()) {
            result[0]=5;
            return 1;
        }
        if (hwnd) queue_win_event(hwnd,EVENT_OBJECT_FOCUS,OBJID_CLIENT,0);
    }
    result[1]=previous;
    result[2]=1;
    return 1;
}

static struct window *next_descendant(struct window *root,struct window *child)
{
    struct window *next=get_first_child(child);
    if (!next) {
        while (child!=root && !(next=get_next_window(child))) child=child->parent;
    }
    return next;
}

/* Use Wine's sent-message queue for top-level HWNDs, including hidden
 * windows. Children receive ordinary posted messages. Neither operation
 * changes the application's window placement or its swap chain. */
EXPORT("displayChanged") void display_changed(unsigned width,unsigned height)
{
    struct window *root=display_desktop ? display_desktop->top_window : NULL;
    if (!root || !width || !height) return;
    const unsigned size=MAKELONG(width,height);
    for (struct window *w=get_first_child(root);w;w=next_descendant(root,w)) {
        if (!w->thread || w->in_destroy) continue;
        if (w->parent==root) send_notify_message(w->handle,WM_DISPLAYCHANGE,32,size);
        else post_message(w->handle,WM_DISPLAYCHANGE,32,size);
    }
}

/* The current desktop's real Wine Z-order is the single source for all
 * three HWND list modes. The bridge appends HWND_BOTTOM to the reply. */
_Static_assert(GUEST_WINDOW_SIBLING_LIMIT==MAX_USER_HANDLES+1,"Wine guest HWND table capacity");
static user_handle_t window_siblings[MAX_USER_HANDLES];
EXPORT("windowSiblingsBuffer") const user_handle_t *window_siblings_buffer(void) { return window_siblings; }
EXPORT("queryWindowSiblings") unsigned query_window_siblings(unsigned tid,unsigned hwnd,unsigned capacity,unsigned mode)
{
    struct object *origin=get_ptid_entry(tid);
    if (!origin || origin->ops!=&thread_ops) return STATUS_INVALID_HANDLE;
    if (capacity>MAX_USER_HANDLES || mode<WINDOW_QUERY_CONTROL_SIBLINGS ||
        mode>WINDOW_QUERY_DESCENDANT_WINDOWS) return STATUS_INVALID_PARAMETER;
    struct window *desktop=display_desktop ? display_desktop->top_window : NULL;
    struct window *root=NULL,*first=NULL;
    if (mode==WINDOW_QUERY_DESKTOP_WINDOWS) {
        if (hwnd) return STATUS_INVALID_PARAMETER;
        if (desktop) first=get_first_child(desktop);
    } else {
        struct window *win=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
        if (!win || win->desktop!=display_desktop || (!win->thread && !is_desktop_window(win))) return STATUS_INVALID_HANDLE;
        if (mode==WINDOW_QUERY_CONTROL_SIBLINGS) {
            if (!win->thread || !win->parent || !win->is_linked) return STATUS_INVALID_HANDLE;
            first=win;
        } else {
            root=win;
            first=get_first_child(root);
        }
    }

    /* Iterative preorder mirrors pinned Wine get_window_list(children=TRUE).
     * Follow the parent links instead of recursing on guest-controlled depth. */
    unsigned count=0;
    for (struct window *child=first;child;) {
        if (count==MAX_USER_HANDLES) return STATUS_INVALID_PARAMETER;
        if (count<capacity) window_siblings[count]=child->handle;
        ++count;
        child=root ? next_descendant(root,child) : get_next_window(child);
    }
    result[0]=count+1; /* the extra HWND_BOTTOM terminator */
    return count>capacity ? STATUS_BUFFER_TOO_SMALL : STATUS_SUCCESS;
}

static bool can_reparent_top_level(const struct window *w)
{
    return w->has_surface_geometry && w->frame_recorded && !w->owner &&
           !w->modal_owner && !w->modal_child &&
           !w->frame_left && !w->frame_top && !w->frame_right && !w->frame_bottom &&
           !(w->shared->info.style.ws & (WS_VISIBLE|WS_MINIMIZE|WS_MAXIMIZE));
}

EXPORT("caret") unsigned guest_caret(unsigned tid,unsigned hwnd,unsigned action,int x,int y)
{
    struct object *thread=get_ptid_entry(tid);
    if (!thread || thread->ops!=&thread_ops || action>CARET_SET_POSITION ||
        (hwnd && (action==CARET_DESTROY || action>=CARET_GET_POSITION))) return ERROR_INVALID_PARAMETER;
    current=(struct thread *)thread;
    if (action==CARET_CREATE) {
        const struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
        if (!w || w->in_destroy) return ERROR_INVALID_WINDOW_HANDLE;
        if (w->thread!=current) return ERROR_ACCESS_DENIED;
        if (x<1 || y<1) return ERROR_INVALID_PARAMETER;
    }
    if (!current->queue && (!start_display() || !init_thread_queue(current))) return ERROR_NOT_ENOUGH_MEMORY;

    struct thread_input *input=current->queue->input;
    input_shm_t *state=input->shared;
    if (action==CARET_CREATE || action==CARET_DESTROY) {
        const bool create=action==CARET_CREATE;
        const int left=create && state->caret==hwnd ? state->caret_rect.left : 0;
        const int top=create && state->caret==hwnd ? state->caret_rect.top : 0;
        if (create && ((int64_t)left+x>INT_MAX || (int64_t)top+y>INT_MAX)) return ERROR_INVALID_PARAMETER;
        SHARED_WRITE_BEGIN(state,input_shm_t) {
            set_caret_window(input,shared,create ? hwnd : 0);
            if (create) {
                shared->caret_rect.right=left+x;
                shared->caret_rect.bottom=top+y;
            }
        } SHARED_WRITE_END;
    } else if (action==CARET_GET_POSITION) {
        result[0]=state->caret_rect.left;
        result[1]=state->caret_rect.top;
    } else if (action==CARET_SET_POSITION) {
        const struct rectangle old=state->caret_rect;
        const int64_t right=(int64_t)x+old.right-old.left, bottom=(int64_t)y+old.bottom-old.top;
        if (right>INT_MAX || bottom>INT_MAX) return ERROR_INVALID_PARAMETER;
        SHARED_WRITE_BEGIN(state,input_shm_t) {
            shared->caret_rect=(struct rectangle){x,y,right,bottom};
        } SHARED_WRITE_END;
        if (x!=old.left || y!=old.top) input->caret_state=1;
    } else {
        if (hwnd && hwnd!=state->caret) return ERROR_ACCESS_DENIED;
        if (action==CARET_SHOW && input->caret_hide>0) --input->caret_hide;
        if (action==CARET_HIDE && input->caret_hide<INT_MAX) ++input->caret_hide;
        input->caret_state=action==CARET_SHOW && !input->caret_hide;
    }
    /* Publish Wine's effective visibility after nested Hide/Show calls.
     * GetCaretPos retains its original two-word reply. */
    if (action!=CARET_GET_POSITION) {
        result[0]=input->caret_hide ? 0 : state->caret;
        result[1]=state->caret_rect.left;
        result[2]=state->caret_rect.top;
        result[3]=state->caret_rect.right;
        result[4]=state->caret_rect.bottom;
    }
    return ERROR_SUCCESS;
}

/* The browser already delivers keyboard input to Wine's queue_keyboard_message.
 * Share its hotkey list and conflict rules across all guest processes. */
/* The accent policy is an atomic four-DWORD window attribute. */
EXPORT("windowAccent") unsigned window_accent(unsigned tid,user_handle_t hwnd,unsigned set,
                                               unsigned state,unsigned flags,unsigned color,unsigned animation)
{
    current=get_ptid_entry(tid);
    if (!current) return ERROR_INVALID_PARAMETER;
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!w || !w->thread || w->in_destroy || w->desktop!=display_desktop) return ERROR_INVALID_WINDOW_HANDLE;
    if (set) {
        if (w->thread->process!=current->process) return ERROR_ACCESS_DENIED;
        if (state>5) return ERROR_INVALID_PARAMETER;
        w->dwm_accent[0]=state;
        w->dwm_accent[1]=flags;
        w->dwm_accent[2]=color;
        w->dwm_accent[3]=animation;
    }
    memcpy(result,w->dwm_accent,sizeof(w->dwm_accent));
    return ERROR_SUCCESS;
}

EXPORT("hotKey") unsigned guest_hot_key(unsigned tid,user_handle_t hwnd,int id,unsigned flags,unsigned key,int add)
{
    current=get_ptid_entry(tid);
    if (!current) return ERROR_INVALID_PARAMETER;
    if (!start_display() || !init_thread_queue(current)) return ERROR_NOT_ENOUGH_MEMORY;
    if (hwnd) {
        struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
        if (!w) return ERROR_INVALID_WINDOW_HANDLE;
        if (w->thread!=current) return ERROR_WINDOW_OF_OTHER_THREAD;
        hwnd=w->handle;
    }
    const unsigned modifiers=MOD_ALT|MOD_CONTROL|MOD_SHIFT|MOD_WIN;
    if (add && (key>255 || flags&~(modifiers|MOD_NOREPEAT))) return ERROR_INVALID_PARAMETER;
    struct hotkey *entry,*match=NULL;
    LIST_FOR_EACH_ENTRY(entry,&display_desktop->hotkeys,struct hotkey,entry) {
        if (add && entry->vkey==key && (entry->flags&modifiers)==(flags&modifiers))
            return ERROR_HOTKEY_ALREADY_REGISTERED;
        if (entry->queue==current->queue && entry->win==hwnd && entry->id==id) match=entry;
    }
    if (!add) {
        if (!match) return ERROR_HOTKEY_NOT_REGISTERED;
        list_remove(&match->entry);
        free(match);
        return ERROR_SUCCESS;
    }
    if (!match) {
        match=mem_alloc(sizeof(*match));
        if (!match) return ERROR_NOT_ENOUGH_MEMORY;
        list_add_tail(&display_desktop->hotkeys,&match->entry);
        match->queue=current->queue;
        match->id=id;
        match->win=hwnd;
    }
    match->vkey=key;
    match->flags=flags;
    return ERROR_SUCCESS;
}

/* Update both supported usages atomically. Wine owns the allocation until
 * process_destroy and checks RIDEV_NOLEGACY during hardware dispatch. */
EXPORT("registerRawInput") unsigned register_raw_input(unsigned tid,unsigned mouse,unsigned mflags,
                                                       unsigned keyboard,unsigned kflags)
{
    current=get_ptid_entry(tid);
    if (!current) return ERROR_INVALID_THREAD_ID;
    struct process *p=current->process;
    const unsigned targets[]={mouse,keyboard};
    for (unsigned i=0;i<2;i++) if (targets[i]) {
        struct window *w=get_user_object(targets[i],NTUSER_OBJ_WINDOW);
        if (!w || !w->thread || w->in_destroy || w->thread->process!=p) return ERROR_INVALID_WINDOW_HANDLE;
    }
    if (!p->rawinput_devices) {
        p->rawinput_devices=mem_alloc(2*sizeof(*p->rawinput_devices));
        if (!p->rawinput_devices) return ERROR_NOT_ENOUGH_MEMORY;
    }
    p->rawinput_device_count=0;
    p->rawinput_mouse=NULL;
    p->rawinput_kbd=NULL;
    if (!(mflags&RIDEV_REMOVE)) {
        struct rawinput_device *d=&p->rawinput_devices[p->rawinput_device_count++];
        *d=(struct rawinput_device){MAKELONG(HID_USAGE_GENERIC_MOUSE,HID_USAGE_PAGE_GENERIC),mflags,mouse};
        p->rawinput_mouse=d;
    }
    if (!(kflags&RIDEV_REMOVE)) {
        struct rawinput_device *d=&p->rawinput_devices[p->rawinput_device_count++];
        *d=(struct rawinput_device){MAKELONG(HID_USAGE_GENERIC_KEYBOARD,HID_USAGE_PAGE_GENERIC),kflags,keyboard};
        p->rawinput_kbd=d;
    }
    return 0;
}

/* A frameless popup with full frame extension owns the alpha of its
 * redirected surface, including the clear behind its child windows.
 * A non-layered child draws on its top-level window's redirected surface.
 * Accumulate client origins in the same coordinates as the DWM margins,
 * independent of the density of the DC's backing store. */
static bool dwm_glass_dc(const struct window *w,const int *margins)
{
    const unsigned style=w->shared->info.style.ws;
    if (!(style&WS_CHILD)) {
        const int *m=margins ? margins : w->dwm_margins;
        return (style&WS_POPUP) && !(style&(WS_CAPTION|WS_THICKFRAME)) &&
               !(w->shared->info.style.ex&WS_EX_LAYERED) &&
               (m[0]<0 || m[1]<0 || m[2]<0 || m[3]<0);
    }
    int64_t x=0,y=0;
    const struct window *p=w;
    while (p && (p->shared->info.style.ws&WS_CHILD)) {
        if (!p->frame_recorded || (p->shared->info.style.ex&WS_EX_LAYERED)) return false;
        x+=(int64_t)p->window_rect.left+p->frame_left;
        y+=(int64_t)p->window_rect.top+p->frame_top;
        p=p->parent;
    }
    if (!p || p==display_desktop->top_window || !p->frame_recorded) return false;
    const int *m=margins ? margins : p->dwm_margins;
    if (!(m[0]|m[1]|m[2]|m[3])) return false;
    if (m[0]<0 || m[1]<0 || m[2]<0 || m[3]<0 || (int64_t)m[0]+m[1]>=p->client_rect.right ||
        (int64_t)m[2]+m[3]>=p->client_rect.bottom) return true;
    /* A client spanning glass and opaque content keeps the normal DC. */
    return (m[0] && x+w->client_rect.right<=m[0]) || (m[1] && x>=p->client_rect.right-m[1]) ||
           (m[2] && y+w->client_rect.bottom<=m[2]) || (m[3] && y>=p->client_rect.bottom-m[3]);
}

EXPORT("windowCommand") int window_command(unsigned tid,unsigned hwnd,unsigned op,unsigned arg)
{
    current=get_ptid_entry(tid);
    if (op==GUI_CHANGE_FOCUS) return change_guest_focus(hwnd,arg);
    if (op==GUI_LAST_INPUT_TIME && current && !hwnd) {
        result[0]=last_input_time;
        return 1;
    }
    if (op==GUI_ALLOW_FOREGROUND_WINDOW) {
        result[0]=ERROR_ACCESS_DENIED;
        if (!current || hwnd || !start_display() || !is_current_process_foreground(display_desktop)) return 1;
        if (arg!=UINT_MAX) {
            struct process *grantee=get_process_from_id(arg);
            result[0]=ERROR_INVALID_PARAMETER;
            if (!grantee) return 1;
            const bool running=grantee->running_threads>0;
            release_object(grantee);
            if (!running) return 1;
        }
        foreground_grantee=arg;
        result[0]=0;
        return 1;
    }
    if (op==GUI_PREPARE_SET_PARENT || op==GUI_SET_PARENT) {
        struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
        struct window *parent=arg ? get_user_object(arg,NTUSER_OBJ_WINDOW) :
            (display_desktop ? display_desktop->top_window : NULL);
        result[0]=ERROR_INVALID_WINDOW_HANDLE;
        if (!current || !display_desktop || !w || !parent || !w->parent || !w->thread ||
            w->desktop!=display_desktop || parent->desktop!=display_desktop || w->in_destroy || parent->in_destroy)
            return 1;
        result[0]=ERROR_NOT_SUPPORTED;
        const bool desktop=parent==display_desktop->top_window;
        if (!desktop && !parent->thread) { result[0]=ERROR_INVALID_WINDOW_HANDLE; return 1; }
        if (w->thread!=current || !is_child(w) || !w->frame_recorded || w->modal_owner || w->modal_child ||
            w->is_orphan || (w->shared->info.style.ex&WS_EX_LAYOUTRTL)) return 1;
        if (!desktop && (!can_host_child(parent,w) || !parent->frame_recorded ||
            parent->is_orphan || !is_dpi_awareness_compatible(w,parent) ||
            (parent->shared->info.style.ex&WS_EX_LAYOUTRTL))) return 1;
        if (w->parent==display_desktop->top_window && !can_reparent_top_level(w)) return 1;
        for (struct window *p=w->parent;p && p!=display_desktop->top_window;p=p->parent) {
            if (!p->frame_recorded || !can_host_child(p,w)) return 1;
        }
        unsigned depth=0;
        for (struct window *p=parent;p && p!=display_desktop->top_window;p=p->parent) {
            if (p==w) { result[0]=ERROR_INVALID_PARAMETER; return 1; }
            if (!p->frame_recorded || !can_host_child(p,w)) return 1;
            depth++;
        }
        if (!fits_window_depth(w,depth)) { result[0]=ERROR_INVALID_PARAMETER; return 1; }
        /* Like NtUserSetParent, keep the parent's client-relative position.
         * Moving the child to another client changes its screen origin. */
        const unsigned old_parent=w->parent->handle;
        if (op==GUI_SET_PARENT && !set_parent_window(w,parent)) return 1;
        result[0]=0;
        result[1]=old_parent;
        result[2]=w->window_rect.left;
        result[3]=w->window_rect.top;
        return 1;
    }
    if (op==GUI_POINTER_CAPTURE) {
        if (!current || arg>1 || (arg && hwnd)) return 0;
        if (arg) {
            result[0]=0;
            result[1]=current->queue ? current->queue->input->shared->capture : 0;
            return 1;
        }
        if (!start_display() || !init_thread_queue(current)) {
            result[0]=8;
            return 1;
        }
        if (hwnd) {
            const struct window *target=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
            if (!target || target->in_destroy || target->thread!=current || !target->has_surface_geometry) {
                result[0]=1400;
                return 1;
            }
        }
        struct set_capture_window_reply reply;
        clear_error();
        req_set_capture_window(&(struct set_capture_window_request){.handle=hwnd},&reply);
        if (get_error()) {
            result[0]=5;
            return 1;
        }
        if (reply.previous!=reply.full_handle) {
            if (reply.previous) queue_win_event(reply.previous,EVENT_SYSTEM_CAPTUREEND,OBJID_WINDOW,0);
            if (reply.full_handle) queue_win_event(reply.full_handle,EVENT_SYSTEM_CAPTURESTART,OBJID_WINDOW,0);
        }
        result[0]=0;
        result[1]=reply.previous;
        result[2]=reply.full_handle;
        return 1;
    }
    if (op==GUI_QUERY_GUI_THREAD) {
        if (!current || hwnd || arg>1) return 0;
        result[0]=arg ? (start_display() && init_thread_queue(current)) : current->queue!=NULL;
        return 1;
    }
    if (op==GUI_IN_SEND_MESSAGE) {
        if (!current || hwnd || arg) return 0;
        /* All synchronous sends in this broker are MSG_UNICODE. */
        struct message_result *res=current->queue ? current->queue->recv_result : NULL;
        result[0]=res ? ISMEX_SEND|(res->replied ? ISMEX_REPLIED : 0) : ISMEX_NOSEND;
        return 1;
    }
    if (op==GUI_PROCESS_WINSTATION) {
        if (!current || hwnd || arg) return 0;
        struct process *process=current->process;
        if (!display_winstation && start_display()) {
            display_winstation=alloc_object(&winstation_ops);
            if (display_winstation) {
                display_winstation->flags=WSF_VISIBLE;
                list_init(&display_winstation->desktops);
                list_add_tail(&display_winstation->desktops,&display_desktop->entry);
                display_winstation->input_desktop=display_desktop;
                display_desktop->winstation=display_winstation;
            }
        }
        if (!process->winstation && display_winstation)
            process->winstation=alloc_handle_no_access_check(process,display_winstation,
                READ_CONTROL|WINSTA_READATTRIBUTES|WINSTA_ENUMDESKTOPS,0);
        result[0]=process->winstation ? ERROR_SUCCESS : ERROR_NOT_ENOUGH_MEMORY;
        result[1]=process->winstation;
        return 1;
    }
    if (op==GUI_USER_OBJECT) {
        if (!current || (arg&~READ_CONTROL)) return 0;
        struct object *obj=get_handle_obj(current->process,hwnd,arg,NULL);
        result[0]=ERROR_INVALID_HANDLE;
        if (!obj && get_error()==STATUS_ACCESS_DENIED) result[0]=ERROR_ACCESS_DENIED;
        if (obj) {
            if (obj->ops==&desktop_ops || obj->ops==&winstation_ops || obj->ops==&private_display_ops) {
                result[0]=ERROR_SUCCESS;
                result[1]=station_object(obj);
                result[2]=obj->ops==&winstation_ops ? display_winstation->flags : 0;
                result[3]=obj->ops==&private_display_ops;
            }
            release_object(obj);
        }
        return 1;
    }
    if (op==GUI_THREAD_DESKTOP) {
        if (!current) return 0;
        if (hwnd) {
            /* Validate the process handle and object type before assigning it.
             * Every supported thread desktop is the same display object. */
            struct object *obj=get_handle_obj(current->process,hwnd,0,&desktop_ops);
            result[0]=ERROR_INVALID_HANDLE;
            if (obj) {
                if (obj==&display_desktop->obj) {
                    current->desktop=hwnd;
                    result[0]=ERROR_SUCCESS;
                }
                release_object(obj);
            }
            return 1;
        }

        struct thread *target=get_thread_from_id(arg);
        if (!target || target->state==TERMINATED) {
            if (target) release_object(target);
            result[0]=ERROR_INVALID_PARAMETER;
            return 1;
        }
        struct process *process=current->process;
        /* Handle values are local to a process. For a foreign thread on
         * this desktop, return the caller's handle for the same object. */
        obj_handle_t handle=target->process==process ? target->desktop : 0;
        release_object(target);
        if (!handle) {
            if (!process->desktop && start_display())
                process->desktop=alloc_handle_no_access_check(process,display_desktop,
                    READ_CONTROL|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS,0);
            handle=process->desktop;
        }
        result[0]=handle ? ERROR_SUCCESS : ERROR_NOT_ENOUGH_MEMORY;
        result[1]=handle;
        return 1;
    }
    if (op==GUI_QUERY_MESSAGE_QUEUE) {
        if (!current || hwnd || (arg&~(QS_ALLINPUT|QS_ALLPOSTMESSAGE|QS_SMRESULT)) ||
            !start_display() || !init_thread_queue(current)) return 0;
        struct get_queue_status_reply reply={0};
        req_get_queue_status(&(struct get_queue_status_request){.clear_bits=arg},&reply);
        result[0]=MAKELONG(reply.changed_bits&arg,reply.wake_bits&arg);
        /* Wine win32u/input.c get_input_state reads the queue's current
         * key/button bits. A zero clear mask preserves changed_bits. */
        result[1]=reply.wake_bits&(QS_KEY|QS_MOUSEBUTTON);
        return 1;
    }
    if (op==GUI_SET_ACTIVE_WINDOW) {
        const struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
        if (!current || !current->queue || !current->queue->input) return 0;
        if (hwnd && (!w || w->thread!=current || w->in_destroy || w->desktop!=display_desktop ||
                     !w->frame_recorded || !window_input_enabled(w) ||
                     (w->shared->info.style.ws&(WS_CHILD|WS_MINIMIZE)))) return 0;
        struct thread_input *input=current->queue->input;
        result[0]=input->shared->active;
        result[1]=input->shared->focus;
        result[2]=display_desktop && display_desktop->foreground_input==input;
        if (arg==UINT_MAX) return 1;
        if (arg!=result[0]) return 0;
        struct set_active_window_reply reply={0};
        clear_error();
        req_set_active_window(&(struct set_active_window_request){.handle=hwnd},&reply);
        return !get_error();
    }
    if (op==GUI_DCOMP_CREATE_SHARED) {
        if (!current || arg>4 || (!!hwnd!=!!arg)) return 0;
        clear_error();
        result[1]=result[2]=result[3]=0;
        /* An HWND has separate targets below and above its child windows.
         * The registration belongs to the window, independently of the
         * lifetime of the caller's temporary shared handle. */
        unsigned *target=NULL;
        if (arg) {
            struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
            if (!w || w->handle!=hwnd || !w->thread || w->thread->process!=current->process ||
                w->desktop!=display_desktop || w->in_destroy) return 0;
            target=&w->composition_targets[(arg-1)%2];
            if (arg>=3) {
                result[0]=*target ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
                *target=0;
                return 1;
            }
            if (*target) {
                result[0]=STATUS_OBJECT_NAME_COLLISION;
                return 1;
            }
        }
        unsigned key=0;
        result[0]=create_composition_share(current->process,hwnd,arg ? arg-1 : 0,0,
                                           target ? target : &key,&result[1]);
        return 1;
    }
    if (op==GUI_DCOMP_SURFACE_KEY) {
        if (!current || !hwnd || (arg!=1 && arg!=2)) return 0;
        clear_error();
        result[1]=result[2]=result[3]=0;
        struct composition_surface *surface=(struct composition_surface *)
            get_handle_obj(current->process,hwnd,arg,&composition_surface_ops);
        if (surface) {
            result[1]=surface->presentation_key;
            release_object(surface);
        }
        result[0]=get_error();
        return 1;
    }
    if (op==GUI_DCOMP_OPEN_SHARE_GRAPH || op==GUI_DCOMP_GET_SHARE_KEY) {
        if (!current || !hwnd || arg) return 0;
        clear_error();
        result[1]=result[2]=result[3]=0;
        struct process *process=current->process;
        struct shared_composition *share=(struct shared_composition *)
            get_handle_obj(process,hwnd,1,&composition_ops);
        if (share) {
            if (share->owner_pid!=process->id) set_error(STATUS_ACCESS_DENIED);
            else if (op==GUI_DCOMP_OPEN_SHARE_GRAPH) {
                result[1]=alloc_handle_no_access_check(process,share,get_handle_access(process,hwnd),0);
                if (result[1]) result[2]=share->key;
            } else result[1]=share->key;
            release_object(share);
        }
        result[0]=get_error();
        return 1;
    }
    if (op==GUI_DCOMP_RETAIN_SHARED_TARGET) {
        if (!current || !hwnd || arg>2) return 0;
        clear_error();
        result[1]=result[2]=result[3]=0;
        /* The wire carries a handle from the calling guest process, not an
         * HWND, host NT handle or pointer. Keep rights exactly as granted. */
        struct process *process=current->process;
        /* A commit notification requires a writable event. A visual's
         * input binding retains only a guest composition input sink. */
        struct object *obj=get_handle_obj(process,hwnd,arg==1 ? EVENT_MODIFY_STATE : 0,
            arg==2 ? &composition_input_ops : arg==1 ? &event_ops : NULL);
        if (obj) {
            if (arg==2 || obj->ops==&composition_ops || obj->ops==&event_ops)
                result[1]=alloc_handle_no_access_check(process,obj,get_handle_access(process,hwnd),0);
            else set_error(STATUS_NOT_SUPPORTED);
            release_object(obj);
        }
        result[0]=get_error();
        return 1;
    }
    if (op==GUI_GET_FOCUS || op==GUI_QUERY_INPUT_WINDOW) {
        result[0]=result[1]=result[2]=result[3]=0;
        if (!current || hwnd) return 0;
        if (op==GUI_GET_FOCUS) arg=WINDOW_INPUT_FOCUS;
        /* Wine's desktop foreground input is independent of the caller's
         * queue. Inactive threads can still have active/focused windows. */
        const struct thread_input *input;
        if (arg==WINDOW_INPUT_FOREGROUND)
            input=display_desktop ? display_desktop->foreground_input : NULL;
        else if (arg==WINDOW_INPUT_ACTIVE || arg==WINDOW_INPUT_FOCUS)
            input=current->queue ? current->queue->input : NULL;
        else return 0;
        if (input) result[0]=arg==WINDOW_INPUT_FOCUS ? input->shared->focus : input->shared->active;
        return 1;
    }
    if (op==GUI_POST_QUIT && current && current->queue) {
        req_post_quit_message(&(struct post_quit_message_request){.exit_code=arg},NULL);
        return 1;
    }
    if (op==GUI_QUERY_WINDOW_RELATION && arg==WINDOW_QUERY_DESKTOP) {
        result[0]=result[1]=result[2]=result[3]=0;
        if (!current || (hwnd && hwnd!=(user_handle_t)-3)) result[0]=87;
        else if (hwnd) {
            if (display_desktop && display_desktop->msg_window)
                result[1]=display_desktop->msg_window->handle;
        }
        else if (start_display()) result[1]=display_desktop->top_window->handle;
        else result[0]=8; /* ERROR_NOT_ENOUGH_MEMORY */
        return 1;
    }
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (op==GUI_QUERY_WINDOW_RELATION && arg==WINDOW_QUERY_FULL_HANDLE) {
        result[0]=result[1]=result[2]=result[3]=0;
        if (!current) result[0]=87;
        else if (hwnd==0xfffd || hwnd==0xfffe) result[1]=(int32_t)(int16_t)hwnd;
        else if (hwnd>1 && hwnd<0xfffd && w && w->desktop==display_desktop) result[1]=w->handle;
        else result[1]=hwnd; /* Already full, not an HWND, or currently unknown. */
        return 1;
    }
    if (op==GUI_QUERY_WINDOW_RELATION && (arg==WINDOW_QUERY_UNICODE || arg==WINDOW_QUERY_HUNG)) {
        result[0]=result[1]=result[2]=result[3]=0;
        if (!current || !w || w->desktop!=display_desktop) return 1;
        if (arg==WINDOW_QUERY_UNICODE) result[1]=w->shared->info.wndproc && !w->shared->ansi && !w->ansi_control;
        else if (w->thread && w->thread->queue) result[1]=is_queue_hung(w->thread->queue);
        return 1;
    }
    if (op==GUI_IS_CHILD_WINDOW) {
        const struct window *child=get_user_object(arg,NTUSER_OBJ_WINDOW);
        if (!current || !display_desktop || !w || !child ||
            w->desktop!=display_desktop || child->desktop!=display_desktop) return 0;
        while (child->shared->info.style.ws & WS_CHILD) {
            child=child->parent;
            if (!child || child==display_desktop->top_window) return 0;
            if (child==w) return 1;
        }
        return 0;
    }
    if (op==GUI_READ_WINDOW_CAPTION) {
        result[0]=result[1]=result[2]=result[3]=0;
        return arg==0 && !get_window_caption(tid,hwnd,0);
    }
    if (op==GUI_QUERY_WINDOW_DPI) {
        result[0]=result[1]=result[2]=result[3]=0;
        if (!current || !w || !w->thread || w->desktop!=display_desktop) return 0;
        unsigned context=w->shared->dpi_context;
        result[0]=NTUSER_DPI_CONTEXT_IS_MONITOR_AWARE(context) ?
            w->shared->dpi : NTUSER_DPI_CONTEXT_GET_DPI(context);
        result[1]=context;
        return 1;
    }
    if (op==GUI_READ_WINDOW_GEOMETRY) {
        result[0]=result[1]=result[2]=result[3]=0;
        /* The desktop origin is always (0,0). Its live extent is owned by
         * the browser and shared with GetSystemMetrics. */
        if (current && display_desktop && w && w==display_desktop->top_window) {
            if (arg==WINDOW_GEOMETRY_CLIENT_ORIGIN) return 1;
            if (arg==WINDOW_GEOMETRY_RECT || arg==WINDOW_GEOMETRY_CLIENT_RECT) return 2;
            return 0;
        }
        if (!current || !w || !w->thread || w->desktop!=display_desktop ||
            !w->frame_recorded) return 0;
        const struct rectangle own=w->window_rect;
        int64_t dx=0,dy=0;
        for (struct window *p=w->parent; p && p!=display_desktop->top_window; p=p->parent) {
            if (!p->frame_recorded) return 0;
            dx+=(int64_t)p->window_rect.left+p->frame_left;
            dy+=(int64_t)p->window_rect.top+p->frame_top;
        }
        if (own.left+dx<INT_MIN || own.left+dx>INT_MAX || own.right+dx<INT_MIN || own.right+dx>INT_MAX ||
            own.top+dy<INT_MIN || own.top+dy>INT_MAX || own.bottom+dy<INT_MIN || own.bottom+dy>INT_MAX)
            return 0;
        switch (arg) {
        case WINDOW_GEOMETRY_RECT:
            result[0]=own.left+dx; result[1]=own.top+dy;
            result[2]=own.right+dx; result[3]=own.bottom+dy;
            return 1;
        case WINDOW_GEOMETRY_CLIENT_RECT:
            result[2]=w->client_rect.right-w->client_rect.left;
            result[3]=w->client_rect.bottom-w->client_rect.top;
            return 1;
        case WINDOW_GEOMETRY_CLIENT_ORIGIN:
            result[0]=own.left+dx+w->frame_left;
            result[1]=own.top+dy+w->frame_top;
            result[2]=!!(w->shared->info.style.ex & WS_EX_LAYOUTRTL);
            return 1;
        }
        return 0;
    }
    if (op==GUI_QUERY_WINDOW_THREAD || op==GUI_QUERY_WINDOW_RELATION) {
        result[0]=op==GUI_QUERY_WINDOW_RELATION && arg<=GW_CHILD ? 6 : 1400;
        result[1]=result[2]=result[3]=0;
        const BOOL desktop_relation=op==GUI_QUERY_WINDOW_RELATION &&
            (arg==GW_CHILD || (arg>=WINDOW_QUERY_ANCESTOR_PARENT && arg<=WINDOW_QUERY_LAST_ACTIVE_POPUP)) &&
            display_desktop && w && is_desktop_window(w);
        if (!current || !w || (!w->thread && !desktop_relation) || w->desktop!=display_desktop) return 1;
        result[0]=0;
        if (op==GUI_QUERY_WINDOW_THREAD) {
            result[1]=w->thread->id;
            result[2]=w->thread->process->id;
        } else result[1]=query_window_relation(w,arg);
        return 1;
    }
    if (op==GUI_READ_WINDOW_STYLE || op==GUI_PREPARE_WINDOW_EXSTYLE || op==GUI_WRITE_WINDOW_EXSTYLE ||
        op==GUI_PREPARE_WINDOW_STYLE || op==GUI_WRITE_WINDOW_STYLE) {
        /* Result word 0 holds the Win32 error; zero is also a valid style. */
        result[0]=1400; /* ERROR_INVALID_WINDOW_HANDLE */
        result[1]=result[2]=result[3]=0;
        if (!current || !w || !w->thread || w->desktop!=display_desktop) return 1;
        if (op==GUI_READ_WINDOW_STYLE) {
            result[0]=0;
            switch ((int32_t)arg) {
            case GWLP_HWNDPARENT:
                /* Wine returns the owner for desktop children, including
                 * WS_CHILD windows whose GetParent returns the desktop. */
                result[1]=w->parent==display_desktop->top_window ? window_owner_handle(w) :
                          w->parent ? w->parent->handle : 0;
                break;
            case GWLP_ID:
                result[1]=(uint32_t)w->shared->info.id;
                result[2]=(uint32_t)((uint64_t)w->shared->info.id>>32);
                break;
            case GWL_EXSTYLE: result[1]=w->shared->info.style.ex; break;
            case GWL_STYLE: result[1]=w->shared->info.style.ws; break;
            default: result[0]=1413; break; /* ERROR_INVALID_INDEX */
            }
            return 1;
        }
        if (w->in_destroy) return 1;
        if (w->thread!=current) {
            /* No synchronous inter-thread WndProc transport yet. */
            result[0]=w->thread->process==current->process ? 120 : 5;
            return 1;
        }
        const bool normal=op==GUI_PREPARE_WINDOW_STYLE || op==GUI_WRITE_WINDOW_STYLE;
        const unsigned previous=normal ? w->shared->info.style.ws : w->shared->info.style.ex;
        if (op==GUI_WRITE_WINDOW_STYLE && ((previous^arg)&WS_CHILD)) {
            if (w->parent!=display_desktop->top_window || !can_reparent_top_level(w) ||
                ((arg&WS_CHILD) && (arg&(WS_POPUP|WS_VISIBLE)))) {
                result[0]=ERROR_NOT_SUPPORTED;
                return 1;
            }
        }
        result[0]=0;
        result[1]=previous;
        if (op==GUI_PREPARE_WINDOW_EXSTYLE || op==GUI_PREPARE_WINDOW_STYLE) {
            result[2]=(unsigned)w->shared->info.wndproc;
            result[3]=(unsigned)(w->shared->info.wndproc>>32);
        } else {
            SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
                if (normal) {
                    /* Wine win32u preserves these bits when setting GWL_STYLE. */
                    if (w->parent==display_desktop->top_window) arg|=WS_CLIPSIBLINGS;
                    arg|=previous&WS_MINIMIZE;
                    shared->info.style.ws=arg;
                    w->paint_flags|=PAINT_NONCLIENT;
                } else set_window_ex_style(w,shared,arg);
                fix_window_ex_style(shared);
                result[2]=normal ? shared->info.style.ws : shared->info.style.ex;
            } SHARED_WRITE_END;
        }
        return 1;
    }
    if (op==GUI_IS_WINDOW || op==GUI_GET_WINDOW_BAND || op==GUI_IS_WINDOW_IN_DESTROY) {
        if (!current || !w || w->desktop!=display_desktop) return 0;
        if (op==GUI_IS_WINDOW) return w->thread || is_desktop_window(w);
        if (!w->thread) return 0;
        if (op==GUI_IS_WINDOW_IN_DESTROY) return w->in_destroy;
        /* This desktop creates ordinary windows only. WS_EX_TOPMOST changes
         * z-order within ZBID_DESKTOP, not the window's band. */
        result[0]=1; /* ZBID_DESKTOP */
        return 1;
    }
    if (op==GUI_DCOMP_TARGET || op==GUI_DCOMP_SOURCE) {
        if (!current || !w || !w->thread || w->thread->process!=current->process ||
            w->desktop!=display_desktop) return 0;
        /* XAML hosts composition in an unredirected child HWND. Allow its
         * own target without granting access to a child window's raster. */
        if (w->shared->info.style.ws & WS_CHILD)
            return op==GUI_DCOMP_TARGET && w->has_surface_geometry && !w->in_destroy &&
                   (w->shared->info.style.ex & WS_EX_NOREDIRECTIONBITMAP);
        return op==GUI_DCOMP_TARGET || (w->shared->info.style.ex & WS_EX_LAYERED);
    }
    if (op==GUI_DWM_GET_CHROME) {
        if (!current || !w || !w->thread || w->desktop!=display_desktop) return 0;
        if (arg==DWM_CHROME_VISIBLE_BORDER) {
            /* Child controls share their top-level client's frame metric.
             * They do not have separate browser surfaces to query. */
            while (w->shared->info.style.ws & WS_CHILD) {
                w=w->parent;
                if (!w || !w->thread) return 0;
            }
        } else if (arg!=DWM_CHROME_CAPTION_BUTTONS || (w->shared->info.style.ws & WS_CHILD)) return 0;
        result[0]=w->handle;
        return 1;
    }
    if (op==GUI_DWM_CAPTION_HIT_FIXTURE) {
        if (!current || !w || w->thread!=current || w->desktop!=display_desktop || w->in_destroy ||
            !w->frame_recorded || !w->has_surface_geometry || w->dwm_cloaked) return 0;
        const unsigned style=w->shared->info.style.ws;
        const unsigned required=WS_VISIBLE|WS_CAPTION|WS_SYSMENU;
        if ((style&required)!=required || (style&(WS_CHILD|WS_DISABLED|WS_MINIMIZE))) return 0;
        const struct rectangle rect=w->window_rect;
        const int x=(short)LOWORD(arg), y=(short)HIWORD(arg);
        if (x<rect.left || x>=rect.right || y<rect.top || y>=rect.bottom) return 0;
        result[0]=rect.left; result[1]=rect.top;
        result[2]=rect.right; result[3]=rect.bottom;
        return 1;
    }
    if (op==GUI_DWM_FRAME_BOUNDS) {
        if (!current || !w || !w->thread || w->desktop!=display_desktop ||
            (w->shared->info.style.ws & WS_CHILD)) return 0;
        result[0]=w->window_rect.left; result[1]=w->window_rect.top;
        result[2]=w->window_rect.right; result[3]=w->window_rect.bottom;
        return 1;
    }
    if (op==GUI_DWM_GET_SETTING && (arg==GUI_DWM_CLOAK || arg==DWM_CLOAK_OWNED_REASON_FIXTURE)) {
        if (!current || !w || !w->thread || w->desktop!=display_desktop || w->in_destroy) return 0;
        bool inherited=false, cloaked=false, owned_only=false;
        const struct window *requested=w;
        const bool distinct_reason=arg==DWM_CLOAK_OWNED_REASON_FIXTURE &&
            !(w->shared->info.style.ws & WS_CHILD) && w->thread->process==current->process;
        result[1]=!(w->shared->info.style.ws & WS_CHILD);
        while (w->shared->info.style.ws & WS_CHILD) {
            inherited=true;
            w=w->parent;
            if (!w || !w->thread) break;
        }
        /* Owned popups share their owner's presentation cloak, without
         * becoming WS_CHILD. Bound traversal in case the owner graph cycles. */
        for (unsigned depth=0; w && w->thread && !w->in_destroy && depth<128; depth++) {
            if (w->dwm_cloaked) {
                cloaked=true;
                /* The first node would have won for any direct cloak.
                 * Only a pure owner cloak on a top-level popup is refined. */
                owned_only=distinct_reason && w!=requested;
                break;
            }
            struct window *owner=get_user_object(w->owner,NTUSER_OBJ_WINDOW);
            if (!owner || !owner->thread || owner->thread->process!=w->thread->process ||
                owner->desktop!=display_desktop) break;
            w=owner;
        }
        /* Preserve the ordinary path and every unproven child/mixed result.
         * DWM_CLOAKED_INHERITED = 4, DWM_CLOAKED_APP = 1. */
        result[0]=owned_only ? 4 : cloaked ? (inherited ? 5 : 1) : 0;
        return 1;
    }
    if (op==GUI_DWM_CLOAK) {
        if (!current || !w || !w->thread || w->thread->process!=current->process ||
            w->desktop!=display_desktop || w->in_destroy || (w->shared->info.style.ws & WS_CHILD)) return 0;
        result[0]=w->dwm_cloaked!=(arg!=0);
        w->dwm_cloaked=arg!=0;
        return 1;
    }
    if (op==GUI_DWM_GET_SETTING) {
        if (!current || !w || !w->thread || w->desktop!=display_desktop ||
            (w->shared->info.style.ws & WS_CHILD)) return 0;
        if (arg==GUI_DWM_DARK_MODE) result[0]=w->dwm_dark;
        else if (arg==GUI_DWM_DISABLE_TRANSITIONS) result[0]=w->dwm_no_transitions;
        else if (arg==GUI_DWM_NONCLIENT_RTL) result[0]=w->dwm_rtl;
        else if (arg==GUI_DWM_DISALLOW_PEEK) result[0]=w->dwm_disallow_peek;
        else if (arg==GUI_DWM_EXCLUDED_FROM_PEEK) result[0]=w->dwm_no_preview;
        else if (arg==GUI_DWM_CORNER_PREFERENCE) result[0]=w->dwm_corner;
        else return 0;
        return 1;
    }
    /* Frame changes target a real, top-level surface owned by this guest
     * process. The compositor applies them to the existing window element. */
    if ((op>=GUI_DWM_CAPTION_COLOR && op<=GUI_DWM_CORNER_PREFERENCE) ||
        op==GUI_DWM_EXTEND_FRAME || op==GUI_DWM_DARK_MODE || op==GUI_DWM_DISABLE_TRANSITIONS ||
        op==GUI_DWM_NONCLIENT_RTL || op==GUI_DWM_DISALLOW_PEEK || op==GUI_DWM_EXCLUDED_FROM_PEEK) {
        if (!current || !w || !w->thread || w->thread->process!=current->process ||
            w->desktop!=display_desktop || (w->shared->info.style.ws & WS_CHILD)) return 0;
        if (op==GUI_DWM_DARK_MODE) w->dwm_dark=arg!=0;
        if (op==GUI_DWM_DISABLE_TRANSITIONS) w->dwm_no_transitions=arg!=0;
        if (op==GUI_DWM_NONCLIENT_RTL) w->dwm_rtl=arg!=0;
        if (op==GUI_DWM_DISALLOW_PEEK) w->dwm_disallow_peek=arg!=0;
        if (op==GUI_DWM_EXCLUDED_FROM_PEEK) w->dwm_no_preview=arg!=0;
        if (op==GUI_DWM_CORNER_PREFERENCE) w->dwm_corner=arg;
        return 1;
    }
    /* A helper may contribute opaque pixels to a visible top-level window
     * of its direct parent. It gets a private, initially empty DC, never a
     * view of the owner's drawing memory or access to its message queue. */
    if (op==GUI_CLIENT_RECT) {
        if (!current || !w || !w->thread || w->desktop!=display_desktop) return 0;
        const BOOL foreign=w->thread->process!=current->process;
        if (foreign && (arg!=1 || current->process->parent_id!=w->thread->process->id ||
            w->in_destroy || (w->shared->info.style.ws & (WS_VISIBLE|WS_CHILD))!=WS_VISIBLE ||
            (w->shared->info.style.ex & (WS_EX_LAYERED|WS_EX_NOREDIRECTIONBITMAP)))) return 0;
        result[0]=w->client_rect.right-w->client_rect.left;
        result[1]=w->client_rect.bottom-w->client_rect.top;
        result[2]=w->shared->info.style.ex;
        result[3]=foreign ? 0x80000000u : w->is_layered ? w->layered_flags : 0;
        return 1;
    }
    /* Wine get_window_layered_info distinguishes constant alpha from
     * a per-pixel surface with only WS_EX_LAYERED set. */
    if (op==GUI_GET_LAYERED_ATTRIBUTES) {
        if (!current || !w || !w->thread || w->desktop!=display_desktop || !w->is_layered) return 0;
        result[0]=w->color_key;
        result[1]=w->alpha;
        result[2]=w->layered_flags;
        result[3]=0;
        return 1;
    }
    if (op==GUI_SET_LAYERED_ALPHA) {
        result[0]=1400; /* ERROR_INVALID_WINDOW_HANDLE */
        if (!current || !w || !w->thread || w->in_destroy || w->desktop!=display_desktop) return 1;
        result[0]=5; /* ERROR_ACCESS_DENIED */
        if (w->thread->process!=current->process) return 1;
        result[0]=87; /* ERROR_INVALID_PARAMETER */
        if (!(w->shared->info.style.ex&WS_EX_LAYERED) || arg>255) return 1;
        w->alpha=arg;
        w->color_key=0;
        w->layered_flags=LWA_ALPHA;
        w->is_layered=1;
        result[0]=0;
        return 1;
    }
    if (!current || !w || w->thread!=current) return 0;
    switch (op) {
    case GUI_OWNER_MODAL_FIXTURE:
        return w->handle==hwnd && owner_modal(w,arg);
    case GUI_BEGIN_WINDOW_DESTROY:
        if (w->in_destroy || (arg && (arg!=1 || !w->is_orphan || !w->parent || !w->parent->in_destroy)))
            return 0;
        w->in_destroy=true;
        result[0]=w->thread->queue && w->thread->queue->input->shared->capture==hwnd;
        result[1]=has_delayed_text(hwnd);
        queue_win_event(hwnd,EVENT_OBJECT_DESTROY,OBJID_WINDOW,0);
        return 1;
    case GUI_RELEASE_WINDOW: {
        struct window *owner=modal_window(w->modal_owner);
        if (owner && owner->modal_child!=w->handle) owner=NULL;
        const user_handle_t restored=owner ? modal_retire(w) : 0;
        release_display_window(w);
        result[0]=owner && !owner->in_destroy ? owner->handle : 0;
        result[1]=owner && !owner->in_destroy ? owner->shared->info.style.ws : 0;
        result[2]=restored;
        return 1;
    }
    case GUI_INVALIDATE: {
        if (arg==GUEST_INTERNAL_PAINT || arg==GUEST_NO_INTERNAL_PAINT) {
            if (!is_visible(w)) return 1;
            const bool post=arg==GUEST_INTERNAL_PAINT;
            if (!!(w->paint_flags&PAINT_INTERNAL)!=post) {
                w->paint_flags^=PAINT_INTERNAL;
                inc_window_paint_count(w,post ? 1 : -1);
            }
            return 1;
        }
        if (arg&~(GUEST_INVALIDATE_CREATED|GUEST_INVALIDATE_ERASE)) return 0;
        if (arg&GUEST_INVALIDATE_CREATED) queue_win_event(hwnd,EVENT_OBJECT_CREATE,OBJID_WINDOW,0);
        if (!(w->shared->info.style.ws & WS_VISIBLE)) return 1;
        struct region *r=create_empty_region();
        if (!r) return 0;
        if (arg&GUEST_INVALIDATE_ERASE) w->erase_background=true;
        set_region_rect(r,&w->client_rect);
        set_update_region(w,r);
        return 1;
    }
    case GUI_WINDOW_STYLE:
        if (arg && (w->modal_child || w->modal_owner) && arg!=w->shared->info.style.ws) return 0;
        if (arg) {
            const unsigned prev=w->shared->info.style.ws;
            if ((prev^arg)&WS_MINIMIZE)
                w->restore_to_max=(arg&WS_MINIMIZE) && (prev&WS_MAXIMIZE);
            SHARED_WRITE_BEGIN(w->shared,window_shm_t) {shared->info.style.ws=arg;} SHARED_WRITE_END;
            if ((prev^arg)&WS_MINIMIZE)
                queue_win_event(hwnd,arg&WS_MINIMIZE ? EVENT_SYSTEM_MINIMIZESTART : EVENT_SYSTEM_MINIMIZEEND,
                                OBJID_WINDOW,0);
        }
        result[0]=w->shared->info.style.ws;
        result[1]=w->restore_to_max;
        return 1;
    case GUI_ENABLE_WINDOW: {
        if (w->in_destroy || w->modal_owner || w->modal_child || arg>1) return 0;
        const unsigned previous=w->shared->info.style.ws;
        const unsigned next=arg ? previous&~WS_DISABLED : previous|WS_DISABLED;
        const struct thread_input *input=w->desktop->foreground_input;
        if (!arg && previous!=next && input) {
            const user_handle_t focus=input->shared->focus;
            if (focus==hwnd || is_child_window(hwnd,focus)) release_foreground_keys(w->desktop);
        }
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {shared->info.style.ws=next;} SHARED_WRITE_END;
        if (previous!=next) queue_win_event(hwnd,EVENT_OBJECT_STATECHANGE,OBJID_WINDOW,0);
        result[0]=!!(previous&WS_DISABLED);
        result[1]=next;
        return 1;
    }
    case GUI_SET_OWNER: {
        if (w->modal_owner || w->modal_child) return 0;
        struct set_window_owner_reply reply={0};
        clear_error();
        req_set_window_owner(&(struct set_window_owner_request){.handle=hwnd,.owner=arg},&reply);
        return !get_error();
    }
    case GUI_GET_OWNER:
        result[0]=w->owner;
        return 1;
    case GUI_POST_NULL:
        post_message(hwnd,0,0,0);
        return 1;
    case GUI_CREATE_CHILD: {
        struct window_info info={0};
        info.style.ws=WS_VISIBLE|WS_CHILD;
        info.id=HIWORD(arg);
        current->req_data=&info;
        current->req.request_header.request_size=sizeof(info);
        struct create_window_reply reply={0};
        clear_error();
        req_create_window(&(struct create_window_request){.parent=hwnd,.atom=LOWORD(arg),
            .dpi_context=GUEST_DPI_UNAWARE_CONTEXT,.dpi=GUEST_DESKTOP_DPI,.scale={1,1}},&reply);
        current->req_data=NULL;
        current->req.request_header.request_size=0;
        struct window *child=get_user_object(reply.handle,NTUSER_OBJ_WINDOW);
        if(!child)return 0;
        link_window(child,WINPTR_BOTTOM);
        result[0]=reply.handle;
        return 1;
    }
    case GUI_REQUEST_RESIZE:
    case GUI_REQUEST_MAXIMIZE:
        if (modal_input_blocked(w)) return 0;
        post_message(hwnd,0x80000001,op==GUI_REQUEST_MAXIMIZE ? SIZE_MAXIMIZED : SIZE_RESTORED,arg);
        return 1;
    case GUI_RECORD_WINDOW_FRAME: {
        if (!w->has_surface_geometry || (arg&~(GUEST_FRAME_HAS_MENU|GUEST_FRAME_ANSI_CONTROL))) return 0;
        /* An ANSI control uses a Unicode implementation behind the thunk.
         * Keep the public encoding separate from the internal procedure. */
        w->ansi_control=!!(arg&GUEST_FRAME_ANSI_CONTROL);
        const unsigned style=w->shared->info.style.ws;
        const int border=GUEST_FRAME_BORDER(style);
        w->frame_left=w->frame_right=w->frame_bottom=border;
        w->frame_top=border+GUEST_CAPTION_INSET(style)
            +((arg&GUEST_FRAME_HAS_MENU) && (style&WS_CAPTION) ? GUEST_FRAME_MENU : 0);
        w->window_rect.right=w->window_rect.left+w->client_rect.right+w->frame_left+w->frame_right;
        w->window_rect.bottom=w->window_rect.top+w->client_rect.bottom+w->frame_top+w->frame_bottom;
        if (!w->frame_recorded && !(style&(WS_VISIBLE|WS_CHILD)) && (style&WS_CAPTION)==WS_CAPTION)
            w->initial_size_pending=true;
        w->frame_recorded=true;
        return 1;
    }
    case GUI_READ_NORMAL_PLACEMENT: {
        if (!w->frame_recorded || w->in_destroy || w->parent!=display_desktop->top_window) return 0;
        struct rectangle rect=w->window_rect;
        if (((w->shared->info.style.ws&WS_MAXIMIZE) || w->restore_to_max) &&
            w->normal_placement.right>w->normal_placement.left)
            rect=w->normal_placement;
        result[0]=rect.left; result[1]=rect.top;
        result[2]=rect.right; result[3]=rect.bottom;
        return 1;
    }
    case GUI_RESIZE:
    case GUI_RESIZE_MAXIMIZED: {
        unsigned width=LOWORD(arg), height=HIWORD(arg);
        if (!width || !height) return 0;
        const bool maximized=!!(w->shared->info.style.ws&WS_MAXIMIZE);
        if (op==GUI_RESIZE_MAXIMIZED) {
            if (!maximized) w->normal_placement=w->window_rect;
            w->window_rect.left=w->window_rect.top=0;
        } else if (maximized && w->normal_placement.right>w->normal_placement.left) {
            w->window_rect.left=w->normal_placement.left;
            w->window_rect.top=w->normal_placement.top;
        }
        w->client_rect=w->surface_rect=w->visible_rect=(struct rectangle){0,0,width,height};
        w->window_rect.right=w->window_rect.left+(int)width+w->frame_left+w->frame_right;
        w->window_rect.bottom=w->window_rect.top+(int)height+w->frame_top+w->frame_bottom;
        return 1;
    }
    case GUI_SET_REDRAW:
        /* DefWindowProc consumes pending paints before clearing WS_VISIBLE.
         * The last pixels stay on screen until the application redraws. */
        if (!arg) {
            validate_whole_window(w);
            validate_children(w);
        }
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {
            if (arg) shared->info.style.ws|=WS_VISIBLE;
            else shared->info.style.ws&=~WS_VISIBLE;
        } SHARED_WRITE_END;
        return 1;
    case GUI_SHOW: {
        const bool changed=!(w->shared->info.style.ws&WS_VISIBLE);
        result[0]=changed && w->initial_size_pending;
        result[1]=w->client_rect.right;
        result[2]=w->client_rect.bottom;
        w->initial_size_pending=false;
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {shared->info.style.ws |= WS_VISIBLE;} SHARED_WRITE_END;
        if (changed) {
            w->erase_background=true;
            queue_win_event(hwnd,EVENT_OBJECT_SHOW,OBJID_WINDOW,0);
        }
        return 1;
    }
    case GUI_HIDE: {
        if (w->modal_owner || w->modal_child) return 0;
        const bool changed=(w->shared->info.style.ws&WS_VISIBLE)!=0;
        SHARED_WRITE_BEGIN(w->shared,window_shm_t) {shared->info.style.ws &= ~WS_VISIBLE;} SHARED_WRITE_END;
        validate_whole_window(w);
        if (changed) queue_win_event(hwnd,EVENT_OBJECT_HIDE,OBJID_WINDOW,0);
        return 1;
    }
    case GUI_BEGIN_PAINT:
        result[3]=(w->update_region ? 0 : GUEST_PAINT_EMPTY) |
                  (dwm_glass_dc(w,NULL) ? GUEST_PAINT_GLASS : 0);
        validate_whole_window(w);
        result[0]=w->client_rect.right;
        result[1]=w->client_rect.bottom;
        result[2]=w->erase_background;
        w->erase_background=false;
        return 1;
    case GUI_WINDOW_UPDATE_FLAGS:
        if (w->in_destroy) return 0;
        result[0]=is_visible(w) && get_update_flags(w,UPDATE_PAINT|UPDATE_INTERNALPAINT);
        return 1;
    case GUI_GET_WNDPROC:
        result[0]=(unsigned)w->shared->info.wndproc;
        result[1]=(unsigned)(w->shared->info.wndproc>>32);
        result[2]=w->shared->ansi;
        result[3]=0;
        return 1;
    case GUI_ACTIVATE:
    case GUI_SET_FOREGROUND_WINDOW:
    case GUI_HOST_ACTIVATE:
    case GUI_HOST_DEACTIVATE: {
        if (op==GUI_HOST_ACTIVATE && (w->shared->info.style.ws&WS_MINIMIZE)) {
            if (!is_visible(w) || (w->shared->info.style.ws&(WS_CHILD|WS_DISABLED)) || modal_input_blocked(w))
                return 0;
            post_message(hwnd,WM_SYSCOMMAND,SC_RESTORE,0);
            return 1;
        }
        if (op==GUI_HOST_DEACTIVATE ? modal_input_blocked(w) : !window_input_enabled(w)) return 0;
        const unsigned target=op==GUI_HOST_DEACTIVATE ? 0 : hwnd;
        struct thread_input *old=w->desktop->foreground_input;
        unsigned previous_active=0;
        if (op==GUI_SET_FOREGROUND_WINDOW) {
            if (!is_visible(w) || (w->shared->info.style.ws&(WS_CHILD|WS_MINIMIZE))) return 0;
            const bool another_queue=old && old!=current->queue->input && old->shared->active;
            const bool granted=foreground_grantee==UINT_MAX || foreground_grantee==current->process->id;
            if (another_queue && !granted && !is_current_process_foreground(w->desktop)) return 0;
            if (another_queue) release_foreground_keys(w->desktop);
            struct set_foreground_window_reply foreground={0};
            clear_error();
            req_set_foreground_window(&(struct set_foreground_window_request){.handle=target,.internal=granted},&foreground);
            if (get_error()) return 0;
            previous_active=foreground.previous;
            if (another_queue) {
                struct window *old_active=get_user_object(previous_active,NTUSER_OBJ_WINDOW);
                if (old_active && old_active->thread && old_active->thread->queue->input==old) {
                    struct thread *caller=current;
                    current=old_active->thread;
                    struct set_active_window_reply deactivated={0};
                    struct set_focus_window_reply defocused={0};
                    req_set_active_window(&(struct set_active_window_request){0},&deactivated);
                    req_set_focus_window(&(struct set_focus_window_request){0},&defocused);
                    post_message(previous_active,WM_NCACTIVATE,FALSE,target);
                    post_message(previous_active,WM_ACTIVATE,WA_INACTIVE,target);
                    if (defocused.previous) post_message(defocused.previous,WM_KILLFOCUS,target,0);
                    current=caller;
                }
            }
        }
        if (!target && current->queue->input->shared->focus!=hwnd &&
            current->queue->input->shared->active!=hwnd) return 1;
        if (old && ((op==GUI_HOST_ACTIVATE && old->shared->active!=hwnd) ||
                    (op==GUI_HOST_DEACTIVATE && old==current->queue->input)))
            release_foreground_keys(w->desktop);
        if (current->queue->input->shared->focus!=target) revoke_removed_key(current->id);
        struct set_active_window_reply active={0};
        struct set_focus_window_reply focus={0};
        clear_error();
        if (target && op!=GUI_SET_FOREGROUND_WINDOW)
            set_foreground_input(w->desktop,current->process,current->queue->input);
        req_set_active_window(&(struct set_active_window_request){.handle=target},&active);
        req_set_focus_window(&(struct set_focus_window_request){.handle=target},&focus);
        if (!get_error() && op!=GUI_ACTIVATE && op!=GUI_SET_FOREGROUND_WINDOW && active.previous!=target) {
            if (active.previous) post_message(active.previous,WM_ACTIVATE,WA_INACTIVE,target);
            if (target) post_message(target,WM_ACTIVATE,WA_ACTIVE,active.previous);
        }
        if (!get_error() && op!=GUI_ACTIVATE && op!=GUI_SET_FOREGROUND_WINDOW && focus.previous!=target) {
            if (focus.previous) post_message(focus.previous,WM_KILLFOCUS,target,0);
            if (target) post_message(target,WM_SETFOCUS,focus.previous,0);
        }
        if (!get_error() && target) {
            if (active.previous!=target || (old && old!=current->queue->input))
                queue_win_event(target,EVENT_SYSTEM_FOREGROUND,OBJID_WINDOW,0);
            if (focus.previous!=target) queue_win_event(target,EVENT_OBJECT_FOCUS,OBJID_CLIENT,0);
        }
        result[0]=focus.previous;
        result[1]=active.previous;
        result[2]=previous_active;
        return !get_error();
    }
    case GUI_MENU_COMMAND:
        if (modal_input_blocked(w)) return 0;
        post_message(hwnd,WM_COMMAND,LOWORD(arg),0);
        return 1;
    case GUI_SYSTEM_COMMAND:
        if (!window_input_enabled(w) || !is_visible(w) || !(w->shared->info.style.ws&WS_SYSMENU)) return 0;
        post_message(hwnd,WM_SYSCOMMAND,arg,0);
        return 1;
    case GUI_CLOSE:
        if (modal_input_blocked(w)) return 0;
        post_message(hwnd,WM_CLOSE,0,0);
        return 1;
    }
    return 0;
}
EXPORT("extendDwmFrame") int extend_dwm_frame(unsigned tid,unsigned hwnd,int left,int right,int top,int bottom)
{
    if (!window_command(tid,hwnd,GUI_DWM_EXTEND_FRAME,0)) return 0;
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    const int margins[]={left,right,top,bottom};
    if (!memcmp(w->dwm_margins,margins,sizeof(margins))) return 1;
    /* Repaint windows that enter or leave the extension. */
    for (struct window *c=w;c;c=next_descendant(w,c)) {
        if (c->in_destroy || !is_visible(c) || dwm_glass_dc(c,NULL)==dwm_glass_dc(c,margins)) continue;
        struct region *update=create_empty_region();
        if (update) {
            set_region_rect(update,&c->client_rect);
            set_update_region(c,update);
            c->erase_background=true;
        }
    }
    memcpy(w->dwm_margins,margins,sizeof(margins));
    return 1;
}

/* Native drivers report an HWND for a pointer surface; keyboard events have
 * no target HWND. Wine routes them through the desktop foreground input. */
static struct window *pointer_capture_target(const struct window *source)
{
    const struct thread_input *input=source->desktop->foreground_input;
    if (!input || !input->shared->capture)
        input=source->thread->queue ? source->thread->queue->input : NULL;
    if (!input) return NULL;
    struct window *target=get_user_object(input->shared->capture,NTUSER_OBJ_WINDOW);
    return target && target->thread && !target->in_destroy && target->has_surface_geometry &&
        is_visible(target) && window_input_enabled(target) ? target : NULL;
}

static void pointer_client_origin(const struct window *w,int64_t *x,int64_t *y)
{
    for (; w && w!=display_desktop->top_window; w=w->parent) {
        *x+=(int64_t)w->window_rect.left+w->frame_left;
        *y+=(int64_t)w->window_rect.top+w->frame_top;
    }
}

static int send_pointer_input(unsigned tid,unsigned hwnd,int x,int y,unsigned buttons,int delta)
{
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!w || !w->thread || w->thread->id!=tid) return 0;
    struct window *captured=pointer_capture_target(w);
    if (!captured && !window_input_enabled(w)) return 0;
    int64_t screen_x=x,screen_y=y;
    pointer_client_origin(w,&screen_x,&screen_y);
    if (captured && captured!=w) {
        int64_t origin_x=0,origin_y=0;
        pointer_client_origin(captured,&origin_x,&origin_y);
        int64_t local_x=screen_x-origin_x,local_y=screen_y-origin_y;
        if (local_x<INT_MIN || local_x>INT_MAX || local_y<INT_MIN || local_y>INT_MAX) return 0;
        x=local_x;
        y=local_y;
        w=captured;
        hwnd=w->handle;
    }
    int64_t left=(int64_t)x+w->frame_left, top=(int64_t)y+w->frame_top;
    if (!captured && !(buttons&(MOUSEEVENTF_LEFTUP|MOUSEEVENTF_RIGHTUP|MOUSEEVENTF_MIDDLEUP|MOUSEEVENTF_XUP)) &&
        w->win_region &&
        (left<INT_MIN || left>INT_MAX || top<INT_MIN || top>INT_MAX ||
         !point_in_region(w->win_region,left,top))) return 0;
    current=w->thread;
    struct send_hardware_message_request req={.win=hwnd,.input.type=INPUT_MOUSE};
    req.input.mouse.x=x; req.input.mouse.y=y;
    req.input.mouse.data=(unsigned short)delta;
    /* Keep the event's physical point even when an earlier queued motion
     * causes a captured window to move before this message is retrieved. */
    req.input.mouse.info=((uint64_t)(unsigned)screen_y<<32)|(unsigned)screen_x;
    req.input.mouse.flags=MOUSEEVENTF_ABSOLUTE|MOUSEEVENTF_MOVE|buttons;
    struct send_hardware_message_reply reply;
    clear_error();
    req_send_hardware_message(&req,&reply);
    if (get_error()) return 0;
    if (buttons&(MOUSEEVENTF_LEFTDOWN|MOUSEEVENTF_RIGHTDOWN|MOUSEEVENTF_MIDDLEDOWN|MOUSEEVENTF_XDOWN))
        update_foreground_grant(w->thread->process->id);
    /* The browser sends canvas/client coordinates for message dispatch.
     * A desktop-position query instead uses the accepted surface origin. */
    result[0]=(unsigned)screen_x;
    result[1]=(unsigned)screen_y;
    return 1;
}

EXPORT("pointerInput") int pointer_input(unsigned tid,unsigned hwnd,int x,int y,int down,unsigned button)
{
    /* DOM MouseEvent.button uses 0/1/2 for left/middle/right. */
    static const unsigned flags[][2]={
        {MOUSEEVENTF_LEFTUP,MOUSEEVENTF_LEFTDOWN},
        {MOUSEEVENTF_MIDDLEUP,MOUSEEVENTF_MIDDLEDOWN},
        {MOUSEEVENTF_RIGHTUP,MOUSEEVENTF_RIGHTDOWN},
        {MOUSEEVENTF_XUP,MOUSEEVENTF_XDOWN},
        {MOUSEEVENTF_XUP,MOUSEEVENTF_XDOWN},
    };
    if (button>=sizeof(flags)/sizeof(*flags)) return 0;
    return send_pointer_input(tid,hwnd,x,y,flags[button][!!down],button>=3 ? button-2 : 0);
}

EXPORT("pointerMotion") int pointer_motion(unsigned tid,unsigned hwnd,int x,int y)
{
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!w || !w->thread || w->thread->id!=tid || !is_visible(w) || w->in_destroy || w->dwm_cloaked)
        return 0;
    if ((x<0 || y<0 || x>=w->client_rect.right || y>=w->client_rect.bottom) && !pointer_capture_target(w))
        return 0;
    return send_pointer_input(tid,hwnd,x,y,0,0);
}

EXPORT("pointerWheel") int pointer_wheel(unsigned tid,unsigned hwnd,int x,int y,unsigned horizontal,int delta)
{
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!w || !w->thread || w->thread->id!=tid || !is_visible(w) || w->in_destroy || w->dwm_cloaked ||
        horizontal>1 || !delta || delta<-32768 || delta>32767) return 0;
    if ((x<0 || y<0 || x>=w->client_rect.right || y>=w->client_rect.bottom) && !pointer_capture_target(w))
        return 0;
    return send_pointer_input(tid,hwnd,x,y,horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL,delta);
}

EXPORT("postMouseTracking") int post_mouse_tracking(unsigned tid,unsigned hwnd,unsigned msg,
                                                     unsigned keys,int x,int y)
{
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!w || !w->thread || w->thread->id!=tid || w->in_destroy ||
        (msg!=WM_MOUSELEAVE && msg!=WM_NCMOUSELEAVE && msg!=WM_MOUSEHOVER)) return 0;
    if (msg==WM_MOUSEHOVER && (!is_visible(w) || w->dwm_cloaked || modal_input_blocked(w))) return 0;
    current=w->thread;
    clear_error();
    if (msg==WM_MOUSELEAVE || msg==WM_NCMOUSELEAVE) post_message(hwnd,msg,0,0);
    else post_message(hwnd,msg,keys,MAKELPARAM(x,y));
    return !get_error();
}
/* Convert a same-owner child-local pixel into desktop coordinates while
 * rejecting all ancestor clipping and obsolete client geometry. */
static bool updown_fixture_click_position(const struct window *w,int x,int y,int *sx,int *sy)
{
    int64_t relative_x=x,relative_y=y;
    struct thread *owner=w->thread;
    while (w && w!=display_desktop->top_window) {
        if (w->thread!=owner || !w->has_surface_geometry || !w->frame_recorded || w->in_destroy ||
            !(w->shared->info.style.ws&WS_VISIBLE) || relative_x<0 || relative_y<0 ||
            relative_x>=w->client_rect.right-w->client_rect.left ||
            relative_y>=w->client_rect.bottom-w->client_rect.top) return false;
        relative_x+=(int64_t)w->window_rect.left+w->frame_left;
        relative_y+=(int64_t)w->window_rect.top+w->frame_top;
        w=w->parent;
    }
    if (w!=display_desktop->top_window || relative_x<INT_MIN || relative_x>INT_MAX ||
        relative_y<INT_MIN || relative_y>INT_MAX) return false;
    *sx=relative_x; *sy=relative_y;
    return true;
}
EXPORT("upDownFixtureClick") int updown_fixture_click(unsigned tid,unsigned hwnd,atom_t atom,
                                                     int dx,int dy,int ux,int uy)
{
    struct window *w=updown_fixture_child(hwnd,atom,get_ptid_entry(tid));
    int down_x,down_y,up_x,up_y;
    if (!w || !updown_fixture_click_position(w,dx,dy,&down_x,&down_y) ||
        !updown_fixture_click_position(w,ux,uy,&up_x,&up_y)) return 0;
    /* The genuine full DOM click has already happened. Queue paired native
     * button events before the guest may run its possibly destructive down
     * callback; no browser or guest pointer capture is fabricated. */
    if (!pointer_input(tid,hwnd,dx,dy,1,0) || !pointer_input(tid,hwnd,ux,uy,0,0)) return 0;
    result[0]=up_x;
    result[1]=up_y;
    return 1;
}

/* The DOM reports a trusted paired click only on the opt-in attested
 * Edit canvas. Recompute live ancestor clip and cursor coordinates, never
 * use stale captured dimensions or dispatch arbitrary caller messages. */
EXPORT("childPositionFixtureClick") int child_position_fixture_click(unsigned tid,unsigned hwnd,atom_t edit_atom,
                                                                    int dx,int dy,int ux,int uy)
{
    struct window *w=child_position_target(tid,hwnd);
    int down_x,down_y,up_x,up_y;
    if (!w || !edit_atom || w->atom!=edit_atom ||
        !updown_fixture_click_position(w,dx,dy,&down_x,&down_y) ||
        !updown_fixture_click_position(w,ux,uy,&up_x,&up_y)) return 0;
    if (!pointer_input(tid,hwnd,dx,dy,1,0) || !pointer_input(tid,hwnd,ux,uy,0,0)) return 0;
    result[0]=up_x;
    result[1]=up_y;
    return 1;
}

/* Physical keys held on the browser's guest input surface, not host OS
 * keystate. Track extended modifier variants separately so focus hand-off
 * can send the same real Wine hardware release before clearing the HWND. */
static struct { unsigned char held,scan; } browser_keys[256][2];
#define HOST_TEXT_COOKIE 0x45786554U
static bool printable_keyboard_character(unsigned value);

static int send_browser_key(user_handle_t target,unsigned vk,unsigned scan,unsigned flags,unsigned character)
{
    struct send_hardware_message_request req={.win=target,.input.type=INPUT_KEYBOARD};
    req.input.kbd.vkey=vk; req.input.kbd.scan=scan; req.input.kbd.flags=flags;
    if (character) req.input.kbd.info=((uint64_t)HOST_TEXT_COOKIE<<32)|character;
    struct send_hardware_message_reply reply;
    clear_error();
    req_send_hardware_message(&req,&reply);
    return !get_error();
}
static void release_foreground_keys(struct desktop *desktop)
{
    struct thread_input *input=desktop->foreground_input;
    user_handle_t hwnd=input ? input->shared->focus : 0;
    if (!hwnd && input) hwnd=input->shared->active;
    struct window *focus=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!focus || !focus->thread) return;
    struct thread *saved=current;
    current=focus->thread;
    for (unsigned vk=1;vk<256;vk++) for (unsigned ext=0;ext<2;ext++) {
        if (!browser_keys[vk][ext].held) continue;
        send_browser_key(focus->handle,vk,browser_keys[vk][ext].scan,KEYEVENTF_KEYUP | (ext ? KEYEVENTF_EXTENDEDKEY : 0),0);
        browser_keys[vk][ext].held=0;
    }
    current=saved;
}
static struct window *keyboard_focus(unsigned tid,unsigned hwnd)
{
    if (!display_desktop || !display_desktop->foreground_input) return NULL;
    struct window *focus=get_user_object(display_desktop->foreground_input->shared->focus,NTUSER_OBJ_WINDOW);
    if (!focus || !focus->thread || !window_input_enabled(focus)) return NULL;
    if (hwnd) {
        struct window *source=get_user_object(hwnd,NTUSER_OBJ_WINDOW), *parent=focus;
        if (!source || !source->thread || source->thread->id!=tid || modal_input_blocked(source)) return NULL;
        while (parent && parent!=source) parent=parent->parent;
        if (!parent) return NULL; /* late event from an old or foreign surface */
    }
    return focus;
}

/* Match the same live, enabled focus and surface ownership rules for
 * inline TSF compositions and the ordinary Unicode IME queue. */
EXPORT("compositionTarget") int composition_target(unsigned tid,unsigned hwnd)
{
    struct window *focus=hwnd ? keyboard_focus(tid,hwnd) : NULL;
    if (!focus || focus->shared->ansi) return 0;
    result[0]=focus->handle;
    result[1]=focus->thread->id;
    return 1;
}

/* A posted edit could overtake a queued Backspace or an arrow key. Append
 * the edit to the input queue at arrival, without synthesizing another
 * physical key, triggering a hotkey, or treating the edit ID as a vkey.
 * Allocate both halves of a surrogate pair before publishing either. */
static int queue_composition(struct window *focus,unsigned message,unsigned wp,unsigned lp)
{
    struct thread *saved=current;
    current=focus->thread;
    struct msg_queue *queue=current->queue;
    const struct hw_msg_source source={IMDT_KEYBOARD,IMO_SYSTEM};
    const unsigned time=get_tick_count();
    struct message *messages[2];
    unsigned values[2]={wp}, count=1;
    if (message==WM_IME_CHAR && wp>=0x10000) {
        values[0]=0xd800+((wp-0x10000)>>10);
        values[1]=0xdc00+(wp&0x3ff);
        count=2;
    }
    clear_error();
    for (unsigned i=0;i<count;i++) {
        struct message *msg=messages[i]=alloc_hardware_message(0,source,time,0);
        if (!msg) {
            while (i) free_message(messages[--i]);
            current=saved;
            return 0;
        }
        msg->win=focus->handle;
        msg->msg=message;
        msg->wparam=values[i];
        msg->lparam=lp;
        msg->x=display_desktop->shared->cursor.x;
        msg->y=display_desktop->shared->cursor.y;
    }
    for (unsigned i=0;i<count;i++) list_add_tail(&queue->input->msg_list,&messages[i]->entry);
    set_queue_bits(queue,QS_KEY);
    current=saved;
    return 1;
}

EXPORT("compositionInput") int composition_input(unsigned tid,unsigned hwnd,unsigned id,unsigned length)
{
    struct window *focus=hwnd ? keyboard_focus(tid,hwnd) : NULL;
    if (!focus || focus->handle!=hwnd || focus->shared->ansi || !id || length>GUEST_TSF_LIMIT) return 0;
    return queue_composition(focus,GUEST_TSF_MESSAGE,id,length);
}

/* The browser IME has already consumed the physical keys. Deliver the
 * committed result through WM_IME_CHAR. TSF can consume it on the guest
 * UI thread. DefWindowProcW posts WM_CHAR for ordinary controls. */
EXPORT("committedTextInput") int committed_text_input(unsigned tid,unsigned hwnd,unsigned ch)
{
    if (!hwnd || (ch<=0xffff ? !printable_keyboard_character(ch) : ch>0x10ffff)) return 0;
    struct window *focus=keyboard_focus(tid,hwnd);
    if (!focus || focus->shared->ansi) return 0;
    return queue_composition(focus,WM_IME_CHAR,ch,1);
}

EXPORT("keyboardInput") int keyboard_input(unsigned vk,unsigned scan,unsigned flags,unsigned hwnd,unsigned tid,unsigned character)
{
    if (!vk || vk>255 || scan>255 || (flags & ~(KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY))) return 0;
    struct window *focus=keyboard_focus(tid,hwnd);
    if (!focus) return 0;
    struct thread *saved=current;
    current=focus->thread;
    /* These control characters have the same value as their virtual key.
     * Like printable text they are posted only by TranslateMessage. */
    const bool control=character==vk && (vk==VK_BACK || vk==VK_TAB || vk==VK_RETURN || vk==VK_ESCAPE);
    /* As in Wine's kbd_tables_vkey_to_wchar, Ctrl+A..Z map to U+0001..001a.
     * Record the chord at keydown. Ctrl may be up by TranslateMessage. */
    const bool ctrl_letter=vk>='A' && vk<='Z' && character==vk-'A'+1 &&
        (browser_keys[VK_CONTROL][0].held || browser_keys[VK_CONTROL][1].held) &&
        !(browser_keys[VK_MENU][0].held || browser_keys[VK_MENU][1].held);
    const bool translate=hwnd && !(flags&KEYEVENTF_KEYUP) && !focus->shared->ansi &&
                         (control || ctrl_letter || printable_keyboard_character(character));
    const int sent=send_browser_key(0,vk,scan,flags,translate ? character : 0);
    current=saved;
    if (sent) {
        if (!(flags&KEYEVENTF_KEYUP)) update_foreground_grant(focus->thread->process->id);
        const unsigned ext=!!(flags&KEYEVENTF_EXTENDEDKEY);
        browser_keys[vk][ext].held=!(flags&KEYEVENTF_KEYUP);
        browser_keys[vk][ext].scan=scan;
    }
    return sent;
}
/* Browser text is an explicit Unicode packet, not a virtual-key mapping.
 * Wine stores this UTF-16 scan word intact in the hardware LPARAM. */
#define EDIT_PACKET_COOKIE 0x45786545U
static bool printable_keyboard_character(unsigned value)
{
    return value>=0x20 && value<=0xfffd && !(value>=0x7f && value<=0x9f) &&
           !(value>=0xd800 && value<=0xdfff);
}

EXPORT("translateHostText") int translate_host_text(unsigned tid,unsigned hwnd,unsigned key,unsigned lp,unsigned time)
{
    if (host_text_witness.tid!=tid || host_text_witness.hwnd!=hwnd ||
        host_text_witness.key!=key || host_text_witness.lparam!=lp || host_text_witness.time!=time) return 0;
    const unsigned character=host_text_witness.character;
    host_text_witness.tid=0;
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    struct thread_input *input=display_desktop ? display_desktop->foreground_input : NULL;
    if (!w || !w->thread || w->thread->id!=tid || w->shared->ansi || w->in_destroy ||
        !input || input->shared->focus!=hwnd || modal_input_blocked(w)) return 0;
    current=w->thread;
    clear_error();
    post_message(hwnd,WM_CHAR,character,lp);
    return !get_error();
}

static struct window *edit_packet_focus(unsigned tid,unsigned source,atom_t atom)
{
    struct window *origin=modal_window(source);
    if (!atom || !origin || !origin->thread || origin->thread->id!=tid ||
        origin->in_destroy || modal_input_blocked(origin) ||
        !(origin->shared->info.style.ws&WS_VISIBLE) || !display_desktop->foreground_input)
        return NULL;
    struct thread_input *input=display_desktop->foreground_input;
    struct window *w=modal_window(input->shared->focus), *parent=w;
    if (!w || w->thread!=origin->thread || w->atom!=atom || w->shared->ansi ||
        w->in_destroy || modal_input_blocked(w) ||
        (w->shared->info.style.ws&(WS_CHILD|WS_VISIBLE|WS_DISABLED))!=(WS_CHILD|WS_VISIBLE))
        return NULL;
    bool ansi=true;
    const client_ptr_t proc=get_class_wndproc(w->class,&ansi);
    if (!proc || ansi || w->shared->info.wndproc!=proc) return NULL;
    for (;parent;parent=parent->parent) {
        if (parent->thread!=w->thread || parent->in_destroy ||
            (parent->shared->info.style.ws&(WS_VISIBLE|WS_DISABLED))!=WS_VISIBLE) return NULL;
        if (parent==origin) return parent->handle==input->shared->active ? w : NULL;
    }
    return NULL;
}

EXPORT("editTextPacket") unsigned edit_text_packet(unsigned tid,unsigned source,atom_t atom,
                                                     unsigned code,unsigned up,unsigned expected)
{
    if (up>1 || !printable_keyboard_character(code)) return 0;
    struct window *w=edit_packet_focus(tid,source,atom);
    if (!w || (up && w->handle!=expected)) return 0;
    struct thread_input *input=display_desktop->foreground_input;
    if (!up && ((input->shared->keystate[VK_SHIFT]|input->shared->keystate[VK_CONTROL]|
                 input->shared->keystate[VK_MENU]|input->shared->keystate[VK_LWIN]|
                 input->shared->keystate[VK_RWIN])&0x80)) return 0;
    struct thread *saved=current;
    current=w->thread;
    struct send_hardware_message_request req={.win=w->handle,.input.type=INPUT_KEYBOARD};
    req.input.kbd.scan=code;
    req.input.kbd.flags=KEYEVENTF_UNICODE|(up ? KEYEVENTF_KEYUP : 0);
    req.input.kbd.info=((uint64_t)EDIT_PACKET_COOKIE<<32)|w->handle;
    struct send_hardware_message_reply reply;
    clear_error();
    req_send_hardware_message(&req,&reply);
    const unsigned result=get_error() ? 0 : w->handle;
    current=saved;
    return result;
}

EXPORT("translateEditPacket") int translate_edit_packet(unsigned tid,unsigned hwnd,unsigned lp,atom_t atom)
{
    if (edit_packet_witness.tid!=tid || edit_packet_witness.hwnd!=hwnd ||
        edit_packet_witness.lparam!=lp) return 0;
    revoke_removed_key(tid);
    struct window *focus=modal_window(hwnd);
    if (!focus || !focus->thread || !display_desktop->foreground_input ||
        edit_packet_focus(tid,display_desktop->foreground_input->shared->active,atom)!=focus) return 0;
    current=focus->thread;
    clear_error();
    post_message(hwnd,WM_CHAR,HIWORD(lp),LOWORD(lp));
    return !get_error();
}

static unsigned read_message(unsigned tid,unsigned flags,unsigned hwnd,unsigned first,unsigned last,
                             bool identify_mouse)
{
    current=get_ptid_entry(tid);
    /* The first PeekMessage creates the per-thread queue, even without an HWND. */
    if (!current || (!current->queue && (!start_display() || !init_thread_queue(current)))) return 0;
    if ((flags&PM_REMOVE) && edit_packet_witness.tid==tid) edit_packet_witness.tid=0;
    struct get_message_reply reply;
    unsigned kind=1;
    for (;;) {
        reply=(struct get_message_reply){0};
        clear_error();
        req_get_message(&(struct get_message_request){.flags=flags,.get_win=hwnd,.get_first=first,.get_last=last,
                        .wake_mask=QS_SENDMESSAGE,.changed_mask=QS_ALLINPUT},&reply);
        if (get_error()) return 0;
        if (reply.type==MSG_WINEVENT) {
            /* An unhook cancels records already queued for that handle. */
            struct guest_win_event *hook=get_user_object(winevent_reply.hook,NTUSER_OBJ_HOOK);
            if (!hook || hook->owner!=current || hook->proc!=winevent_reply.hook_proc) continue;
            result[0]=reply.win; result[1]=reply.msg; result[2]=reply.wparam; result[3]=reply.lparam;
            result[4]=winevent_reply.tid; result[5]=reply.time; result[6]=winevent_reply.hook;
            result[7]=winevent_reply.hook_proc; result[8]=winevent_reply.hook_proc>>32;
            return 2;
        }
        if (reply.type==MSG_NOTIFY) kind=4;
        if (reply.type==MSG_UNICODE) kind=5;
        if (reply.type!=MSG_HARDWARE) break;
        /* Hardware already enqueued against an owner before modal entry can
         * never be returned to its now-disabled HWND, even from a PM_NOREMOVE
         * PeekMessage. Retire that exact Wine message and continue. */
        const bool tagged=reply.wparam==VK_PACKET && hardware_reply.source.origin==IMO_HARDWARE &&
            ((uint64_t)hardware_reply.info>>32)==EDIT_PACKET_COOKIE;
        const bool stale=tagged && ((unsigned)hardware_reply.info!=reply.win ||
            !display_desktop->foreground_input ||
            display_desktop->foreground_input->shared->focus!=reply.win);
        const bool blocked=stale || (modal_active_pairs && modal_input_blocked(modal_window(reply.win)));
        if (blocked || (flags&PM_REMOVE))
            req_accept_hardware_message(&(struct accept_hardware_message_request){.hw_id=hardware_reply.hw_id},NULL);
        if (blocked) {
            if (!hardware_reply.hw_id || get_error()) return 0;
            continue;
        }
        if (reply.msg==WM_INPUT) {
            kind=7;
            reply.lparam=hardware_reply.hw_id;
            result[9]=hardware_reply.rawinput.type;
            memset(result+10,0,sizeof(RAWMOUSE));
            if (result[9]==RIM_TYPEMOUSE) {
                hardware_packet.data.mouse.ulExtraInformation=0;
                memcpy(result+10,&hardware_packet.data.mouse,sizeof(RAWMOUSE));
            } else {
                hardware_packet.data.keyboard.ExtraInformation=0;
                memcpy(result+10,&hardware_packet.data.keyboard,sizeof(RAWKEYBOARD));
            }
        }
        if (tagged && (flags&PM_REMOVE) && !get_error() && reply.msg==WM_KEYDOWN &&
            LOWORD(reply.lparam)==1 && printable_keyboard_character(HIWORD(reply.lparam))) {
            edit_packet_witness.tid=tid;
            edit_packet_witness.hwnd=reply.win;
            edit_packet_witness.lparam=(unsigned)reply.lparam;
        }
        /* An accelerator or a hook can drain unrelated messages (or just
         * find an empty queue) between GetMessage and TranslateMessage.
         * Only a subsequent hardware key supersedes the saved keydown.
         * Focus changes and destruction still revoke it immediately. */
        if ((flags&PM_REMOVE) && reply.msg>=WM_KEYFIRST && reply.msg<=WM_KEYLAST &&
            host_text_witness.tid==tid) host_text_witness.tid=0;
        if ((flags&PM_REMOVE) && !get_error() && reply.msg==WM_KEYDOWN &&
            hardware_reply.source.origin==IMO_HARDWARE &&
            ((uint64_t)hardware_reply.info>>32)==HOST_TEXT_COOKIE) {
            host_text_witness.tid=tid;
            host_text_witness.hwnd=reply.win;
            host_text_witness.key=reply.wparam;
            host_text_witness.lparam=reply.lparam;
            host_text_witness.time=reply.time;
            host_text_witness.character=(unsigned)hardware_reply.info;
        }
        if (reply.msg>=WM_MOUSEFIRST && reply.msg<=WM_MOUSELAST) {
            reply.lparam=MAKELONG(reply.x,reply.y);
            if (hardware_reply.source.device==IMDT_MOUSE && hardware_reply.source.origin==IMO_HARDWARE) {
                const int x=(int)(unsigned)hardware_reply.info;
                const int y=(int)((uint64_t)hardware_reply.info>>32);
                struct window *w=get_user_object(reply.win,NTUSER_OBJ_WINDOW);
                /* Wine resolves capture again at dequeue. The hardware
                 * message can still contain a different window's client
                 * coordinates, e.g. when a down handler captured a parent
                 * after the child had already queued the release. */
                if (reply.msg==WM_MOUSEWHEEL || reply.msg==WM_MOUSEHWHEEL)
                    reply.lparam=MAKELONG(x,y);
                else if (w && w->thread==current) {
                    int64_t left=0,top=0;
                    pointer_client_origin(w,&left,&top);
                    reply.lparam=MAKELONG(x-left,y-top);
                }
                if (identify_mouse && w && w->thread==current) {
                    reply.x=x;
                    reply.y=y;
                    kind=pointer_capture_target(w) ? 6 : 3;
                }
            }
        }
        break;
    }
    result[0]=reply.msg; result[1]=reply.win; result[2]=reply.wparam; result[3]=reply.lparam;
    result[4]=(uint64_t)reply.wparam >> 32;
    result[5]=(uint64_t)reply.lparam >> 32;
    result[6]=reply.time; result[7]=reply.x; result[8]=reply.y;
    return kind;
}


/* Block the calling Windows thread on its Wine message queue. The existing
 * server wait transport delivers the completion to the worker mailbox. */
static unsigned worker_wait(unsigned handle,unsigned count,unsigned ms);
static unsigned wait_queue_mask(unsigned tid,unsigned mask)
{
    current=get_ptid_entry(tid);
    if (!current || !current->queue) return STATUS_INVALID_HANDLE;
    struct set_queue_mask_reply reply;
    /* Match Wine win32u/message.c. A hidden child can keep QS_PAINT set
     * without a retrievable WM_PAINT. Recheck ordinary input on change,
     * but always wake for a pending send or its synchronous result. */
    req_set_queue_mask(&(struct set_queue_mask_request){
        .wake_mask=mask&(QS_SENDMESSAGE|QS_SMRESULT),.changed_mask=mask},&reply);
    obj_handle_t handle=alloc_handle_no_access_check(current->process,current->queue,SYNCHRONIZE,0);
    if (!handle) return get_error();
    unsigned status=worker_wait(handle,1,INFINITE);
    close_handle(current->process,handle);
    return status;
}

/* A GUI process becomes input-idle once any thread reaches a message
 * wait. An empty PeekMessage or a kernel object wait is not sufficient.
 * Wine's process_killed / process_destroy own the event reference. */
static struct event *process_idle_event(struct process *process)
{
    if (!process->idle_event) {
        const struct event_init_data init={.manual_reset=1};
        struct object *event=alloc_object(&event_ops);
        if (!event) return NULL;
        if (!event_init(event,&init)) {
            release_object(event);
            return NULL;
        }
        process->idle_event=(struct event *)event;
    }
    return process->idle_event;
}

static void signal_input_idle(struct thread *thread)
{
    if (!thread || thread->process->image_info.subsystem!=IMAGE_SUBSYSTEM_WINDOWS_GUI) return;
    struct event *idle=process_idle_event(thread->process);
    if (idle) set_event(idle);
}

EXPORT("waitMessage") unsigned wait_message(unsigned tid)
{
    signal_input_idle(get_ptid_entry(tid));
    return wait_queue_mask(tid,QS_ALLINPUT);
}

EXPORT("sendGuestWindow") unsigned send_guest_window(unsigned tid,unsigned hwnd,unsigned message,
                                                     uint64_t wp,uint64_t lp,unsigned timeout)
{
    current=get_ptid_entry(tid);
    if (!current || (message>0xffff && message!=GUEST_SET_WINDOW_POS_MESSAGE &&
        message!=GUEST_SET_PARENT_MESSAGE && message!=GUEST_ORDER_CHILD_MESSAGE)) return STATUS_INVALID_PARAMETER;
    struct window *w=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!w || !w->thread || w->thread==current) return ERROR_INVALID_WINDOW_HANDLE;
    if (w->thread->process!=current->process) {
        /* Only pointer-free, server-validated requests cross processes. */
        if (w->handle!=hwnd || w->in_destroy) return ERROR_ACCESS_DENIED;
        if (message==GUEST_SET_PARENT_MESSAGE || message==GUEST_ORDER_CHILD_MESSAGE) {
            if (!is_child(w) || !w->parent || w->parent==display_desktop->top_window ||
                current->process->id!=w->thread->process->parent_id) return ERROR_ACCESS_DENIED;
            if (message==GUEST_SET_PARENT_MESSAGE) {
                struct window *parent=get_user_object((unsigned)wp,NTUSER_OBJ_WINDOW);
                if (lp || !parent || parent->handle!=wp || !parent->thread || parent->in_destroy ||
                    parent->desktop!=w->desktop || parent->thread->process!=current->process) return ERROR_ACCESS_DENIED;
            } else if (!w->parent->thread || w->parent->thread->process!=current->process ||
                       wp>1 || lp) return ERROR_ACCESS_DENIED;
        } else if (message!=WM_RENDERFORMAT || wp!=CF_UNICODETEXT || lp || timeout>5000 ||
                   guest_clipboard.open_thread!=current || !guest_clipboard.rendering ||
                   !has_delayed_text(hwnd)) return ERROR_ACCESS_DENIED;
    }
    if (w->shared->ansi) return ERROR_NOT_SUPPORTED;
    clear_error();
    if (!init_thread_queue(current)) return STATUS_NO_MEMORY;
    req_send_message(&(struct send_message_request){.id=w->thread->id,.type=MSG_UNICODE,
        .win=hwnd,.msg=message,.wparam=wp,.lparam=lp,
        .timeout=timeout==0xffffffffu ? TIMEOUT_INFINITE : -(timeout_t)timeout*10000},NULL);
    return get_error();
}

EXPORT("replyGuestWindow") unsigned reply_guest_window(unsigned tid,uint64_t value)
{
    current=get_ptid_entry(tid);
    if (!current || !current->queue || !current->queue->recv_result) return STATUS_INVALID_PARAMETER;
    reply_message(current->queue,value,0,1,NULL,0);
    return 0;
}

EXPORT("guestWindowResult") unsigned guest_window_result(unsigned tid)
{
    current=get_ptid_entry(tid);
    if (!current || !current->queue || list_empty(&current->queue->send_result)) return STATUS_INVALID_PARAMETER;
    clear_error();
    struct get_message_reply_reply reply={0};
    req_get_message_reply(&(struct get_message_reply_request){0},&reply);
    if (get_error()) return get_error();
    result[0]=reply.result;
    result[1]=(uint64_t)reply.result>>32;
    return 0;
}

EXPORT("waitGuestReply") unsigned wait_guest_reply(unsigned tid)
{
    return wait_queue_mask(tid,QS_SMRESULT|QS_SENDMESSAGE);
}

static obj_handle_t message_wait_handles[MAXIMUM_WAIT_OBJECTS-1];
EXPORT("messageWaitHandles") uintptr_t message_wait_buffer(void) { return (uintptr_t)message_wait_handles; }

static unsigned wait_on_message_queue(unsigned tid,unsigned count,unsigned timeout,
                                      unsigned mask,unsigned flags,bool input_idle)
{
    current=get_ptid_entry(tid);
    if (!current || count>=MAXIMUM_WAIT_OBJECTS || flags&~(MWMO_WAITALL|MWMO_ALERTABLE|MWMO_INPUTAVAILABLE))
        return STATUS_INVALID_PARAMETER;
    clear_error();
    if (!start_display() || !init_thread_queue(current))
        return get_error() ? get_error() : STATUS_NO_MEMORY;
    obj_handle_t queue=alloc_handle_no_access_check(current->process,current->queue,SYNCHRONIZE,0);
    if (!queue) return get_error();
    if (input_idle) signal_input_idle(current);
    struct set_queue_mask_reply reply={0};
    req_set_queue_mask(&(struct set_queue_mask_request){
        .wake_mask=flags&MWMO_INPUTAVAILABLE ? mask : 0,
        .changed_mask=mask,
    },&reply);
    union select_op op={.wait={.op=flags&MWMO_WAITALL ? SELECT_WAIT_ALL : SELECT_WAIT}};
    for (unsigned i=0;i<count;i++) op.wait.handles[i]=message_wait_handles[i];
    op.wait.handles[count++]=queue;
    const abstime_t deadline=timeout==INFINITE ? TIMEOUT_INFINITE : timeout_to_abstime(-(timeout_t)timeout*10000);
    select_on(&op,offsetof(union select_op,wait.handles)+count*sizeof(obj_handle_t),1,
              SELECT_INTERRUPTIBLE|(flags&MWMO_ALERTABLE ? SELECT_ALERTABLE : 0),deadline);
    const unsigned status=get_error();
    close_handle(current->process,queue);
    return status;
}

EXPORT("waitMessageObjects") unsigned wait_message_objects(unsigned tid,unsigned count,unsigned timeout,
                                                           unsigned mask,unsigned flags)
{
    return wait_on_message_queue(tid,count,timeout,mask,flags,true);
}

EXPORT("waitInputIdle") unsigned wait_input_idle(unsigned tid,obj_handle_t handle,unsigned timeout)
{
    current=get_ptid_entry(tid);
    if (!current || handle==~1u) return STATUS_INVALID_PARAMETER;
    clear_error();
    struct process *p=get_process_from_handle(handle,PROCESS_QUERY_LIMITED_INFORMATION);
    if (!p) return STATUS_INVALID_HANDLE;
    unsigned status;
    if (!p->running_threads) status=STATUS_PROCESS_IS_TERMINATING;
    else if (p->image_info.subsystem!=IMAGE_SUBSYSTEM_WINDOWS_GUI) status=ERROR_NOT_GUI_PROCESS;
    else {
        /* Wait for exit as well as the manual-reset idle event. The caller
         * may have query rights only, so use temporary synchronization
         * handles. Processing sent messages here must not signal *our* idle. */
        struct event *idle=process_idle_event(p);
        obj_handle_t exit_handle=idle ? alloc_handle_no_access_check(current->process,p,SYNCHRONIZE,0) : 0;
        obj_handle_t ready=exit_handle ? alloc_handle_no_access_check(current->process,idle,SYNCHRONIZE,0) : 0;
        if (ready) {
            message_wait_handles[0]=exit_handle;
            message_wait_handles[1]=ready;
            status=wait_on_message_queue(tid,2,timeout,QS_SENDMESSAGE,MWMO_INPUTAVAILABLE,false);
            close_handle(current->process,ready);
        } else status=get_error();
        if (exit_handle) close_handle(current->process,exit_handle);
    }
    release_object(p);
    return status;
}

EXPORT("nextMessage") unsigned next_message(unsigned tid) { return read_message(tid,PM_REMOVE,0,0,~0u,false); }
EXPORT("peekMessage") unsigned peek_message(unsigned tid,unsigned flags) { return read_message(tid,flags&PM_REMOVE,0,0,~0u,false); }
EXPORT("peekGuestMessage") unsigned peek_guest_message(unsigned tid,unsigned hwnd,unsigned first,unsigned last,unsigned flags)
{
    return read_message(tid,flags,hwnd,first,last,true);
}
EXPORT("notifyGuestWindow") unsigned notify_guest_window(unsigned tid,unsigned hwnd,unsigned message,uint64_t wparam,uint64_t lparam)
{
    current=get_ptid_entry(tid);
    if (!current) return ERROR_INVALID_THREAD_ID;
    struct window *window=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
    if (!window || !window->thread) return ERROR_INVALID_WINDOW_HANDLE;
    if (window->thread->process!=current->process) return ERROR_ACCESS_DENIED;
    clear_error();
    send_notify_message(hwnd,message,wparam,lparam);
    return get_error();
}

EXPORT("postGuestMessage") unsigned post_guest_message(unsigned tid,unsigned hwnd,unsigned message,uint64_t wparam,uint64_t lparam)
{
    current=get_ptid_entry(tid);
    if (!current) return ERROR_INVALID_THREAD_ID;
    /* Only the destination needs a queue. A worker may post to an HWND
       without having called any other USER function on its own thread. */
    struct thread *receiver=current;
    if (hwnd) {
        struct window *window=get_user_object(hwnd,NTUSER_OBJ_WINDOW);
        if (!window || !window->thread) return ERROR_INVALID_WINDOW_HANDLE;
        if (window->thread->process!=current->process) return ERROR_ACCESS_DENIED;
        receiver=window->thread;
    }
    if (!receiver->queue) return ERROR_INVALID_THREAD_ID;
    clear_error();
    post_guest_to_thread(receiver,hwnd,message,wparam,lparam);
    return get_error();
}

EXPORT("postGuestThreadMessage") unsigned post_guest_thread_message(unsigned tid,unsigned target_tid,
                                                                   unsigned message,uint64_t wparam,uint64_t lparam)
{
    struct object *caller=get_ptid_entry(tid),*target=get_ptid_entry(target_tid);
    if (!caller || caller->ops!=&thread_ops || !target || target->ops!=&thread_ops)
        return ERROR_INVALID_THREAD_ID;
    current=(struct thread *)caller;
    struct thread *receiver=(struct thread *)target;
    if (receiver->process!=current->process) return ERROR_ACCESS_DENIED;
    if (!receiver->queue) return ERROR_INVALID_THREAD_ID;
    clear_error();
    post_guest_to_thread(receiver,0,message,wparam,lparam);
    return get_error();
}

EXPORT("setGuestTimer") unsigned set_guest_timer(unsigned tid,unsigned hwnd,uint64_t id,unsigned rate,uint64_t callback)
{
    current=get_ptid_entry(tid);
    if (!current) return ERROR_INVALID_THREAD_ID;
    if (!current->queue && (!start_display() || !init_thread_queue(current))) return ERROR_NOT_ENOUGH_MEMORY;
    struct set_win_timer_reply reply={0};
    clear_error();
    req_set_win_timer(&(struct set_win_timer_request){.win=hwnd,.msg=WM_TIMER,.id=id,.rate=rate,.lparam=callback},&reply);
    result[0]=reply.id;
    result[1]=(uint64_t)reply.id>>32;
    return get_error();
}

EXPORT("killGuestTimer") unsigned kill_guest_timer(unsigned tid,unsigned hwnd,uint64_t id)
{
    current=get_ptid_entry(tid);
    if (!current || !current->queue) return ERROR_INVALID_THREAD_ID;
    clear_error();
    req_kill_win_timer(&(struct kill_win_timer_request){.win=hwnd,.msg=WM_TIMER,.id=id},NULL);
    return get_error();
}

/* GetKeyboardState observes the last dequeued input state. A scalar
 * GetKeyState may first sync from the virtual desktop if Wine has not
 * locked the queue for pending keyboard/input messages. */
static struct thread_input *keyboard_queue(unsigned tid)
{
    struct object *entry=get_ptid_entry(tid);
    if (!entry || entry->ops!=&thread_ops) return NULL;
    struct thread *thread=(struct thread *)entry;
    return thread->queue ? thread->queue->input : NULL;
}

EXPORT("readKeyboardSnapshot") const void *read_keyboard_snapshot(unsigned tid)
{
    struct thread_input *input=keyboard_queue(tid);
    return input ? (const void *)input->shared->keystate : NULL;
}
static unsigned char keyboard_request[256];
EXPORT("keyboardRequest") void *keyboard_request_buffer(void) { return keyboard_request; }
EXPORT("setKeyboardSnapshot") unsigned set_keyboard_snapshot(unsigned tid)
{
    if (!keyboard_queue(tid)) return STATUS_INVALID_HANDLE;
    current=get_ptid_entry(tid);
    void *saved_data=current->req_data;
    unsigned saved_size=current->req.request_header.request_size;
    current->req_data=keyboard_request;
    current->req.request_header.request_size=sizeof(keyboard_request);
    clear_error();
    req_set_key_state(&(struct set_key_state_request){.async=0},NULL);
    current->req_data=saved_data;
    current->req.request_header.request_size=saved_size;
    transport_keys_changed();
    return get_error();
}
EXPORT("queryQueueKey") unsigned query_queue_key(unsigned tid,unsigned key)
{
    struct thread_input *input=keyboard_queue(tid);
    if (!input || key>=256) return 0;
    sync_input_keystate(input);
    return input->shared->keystate[key]&0x81;
}

EXPORT("queryAsyncKey") unsigned query_async_key(unsigned tid,unsigned key)
{
    struct object *thread=get_ptid_entry(tid);
    if (!thread || thread->ops!=&thread_ops || key>=256) return 0;
    current=(struct thread *)thread;
    struct desktop *desktop=get_thread_desktop(current,0);
    if (!desktop) return 0;
    unsigned state=desktop->shared->keystate[key];
    release_object(desktop);
    if (!(state&0x40)) return state;
    /* The pinned Wine handler consumes the last-pressed edge exactly once. */
    struct get_key_state_request req={.async=1,.key=key};
    struct get_key_state_reply reply={0};
    clear_error();
    req_get_key_state(&req,&reply);
    return get_error() ? 0 : reply.state;
}

EXPORT("inputKeyState") const void *input_key_state(unsigned tid)
{
    struct thread *thread=get_ptid_entry(tid);
    if (!thread || !thread->queue) return NULL;
    sync_input_keystate(thread->queue->input);
    return (const void *)thread->queue->input->shared->keystate;
}
