#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif
/* A browser server session has a single virtual desktop. Wine owns its
 * windows and queues. Its shared objects live inside server linear memory. */
static struct desktop *display_desktop;
static struct winstation *display_winstation;
static const struct rectangle empty_rect;
static struct object *msg_queue_get_sync(struct object *);
static void dispose_queue(struct object *);
static void dispose_input(struct object *);
static void dispose_window(struct object *);
static const struct object_ops window_ops = {.size=sizeof(struct window),.type=&no_type,.destroy=dispose_window};
static int desktop_close_handle(struct object *,struct process *,obj_handle_t);
static const struct object_ops winstation_ops = {
    .size=sizeof(struct winstation),.type=&no_type,.close_handle=desktop_close_handle
};
static const struct object_ops desktop_ops = {
    .size=sizeof(struct desktop),.type=&no_type,.close_handle=desktop_close_handle
};
static const struct object_ops msg_queue_ops = {.size=sizeof(struct msg_queue),.type=&no_type,.get_sync=msg_queue_get_sync,.destroy=dispose_queue};
static const struct object_ops thread_input_ops = {.size=sizeof(struct thread_input),.type=&no_type,.destroy=dispose_input};
#define add_desktop_hook_count(d,t,i) ((void)0)
#define get_current_queue() (current->queue)
static void store_message_result(struct message_result *,lparam_t,unsigned int);
#define set_reply_data_ptr(...) __builtin_trap() /* fixed-size posted messages */
#define attach_parent_thread(w,a) ((void)0) /* top-level windows */
#define set_process_default_desktop(...) ((void)0)
#define set_fd_events(...) __builtin_trap() /* browser session has no queue fd */

/* The only sent-message payload exposed by this display profile is the
 * fixed-size, out-of-context WinEvent record. */
static struct winevent_msg_data winevent_reply;
static void receive_winevent_data(void *data,data_size_t size)
{
    memcpy(&winevent_reply,data,size);
    free(data);
}
