import { generateGui } from "./gui.js";
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { readText, runCommand, indexOf } from "../../build-tools.js";
// Build the browser transport's Wine 11.23 server object subset.

export function buildServer(zig, wine, work, output) {
  const server = join(wine, "server");
  function source(name) {
    return readText(join(server, name));
  }
  function functions(name, ...names) {
    const text = source(name);
    const parts = [];
    for (const symbol of names) {
      const match = new RegExp("^[\\w *]+\\b" + symbol + "\\([^;{}]*\\)\\s*\\{.*?^}", "ms").exec(text);
      if (!match) {
        throw new Error(`Missing Wine function ${name}:${symbol}`);
      }
      parts.push(match[0]);
    }
    return parts.join("\n");
  }
  function segment(name, start, end) {
    const text = source(name);
    return text.slice(indexOf(text, start), indexOf(text, end, indexOf(text, start)));
  }
  function struct(name, tag) {
    return (
      segment(
        name,
        `struct ${tag}
`,
        "\n};",
      ) + "\n};"
    );
  }
  function handler(name, op) {
    return segment(name, `DECL_HANDLER(${op})`, "\n}") + "\n}";
  }
  // Use Wine's AMD64 context declarations without selecting native x86 assembler.
  let header = readText(join(wine, "include/winnt.h"));
  const anchor = "#ifdef __x86_64__\n\n#define CONTEXT_CONTROL CONTEXT_AMD64_CONTROL";
  if (header.split(anchor).length - 1 !== 1) {
    throw new Error("Unexpected Wine CONTEXT layout");
  }
  header = header.replaceAll(anchor, () =>
    anchor.replaceAll("#ifdef __x86_64__", "#if defined(__x86_64__) || defined(__wasm32__)"),
  );
  const fastfail = "#if defined(__aarch64__) || defined(__arm64ec__)\n    register ULONG_PTR val";
  header = header.replaceAll(
    fastfail,
    () => "#if defined(__wasm32__)\n    __builtin_trap();\n#elif " + fastfail.slice(4),
  );
  writeFileSync(join(work, "winnt.h"), header);
  const threadHeader = source("thread.h");
  const threadFields = "    struct object          obj;           /* object header */";
  indexOf(threadHeader,threadFields);
  writeFileSync(join(work,"thread.h"),threadHeader.replace(threadFields,
    threadFields+"\n    unsigned int guest_dpi_context; /* zero inherits the process DPI awareness */"+
    "\n    timeout_t guest_user_time; /* active guest worker time, in 100 ns units */"+
    "\n    uint64_t guest_cycles; /* virtual guest execution counter */"+
    "\n    unsigned int guest_execution_state; /* continuous guest power requests */"));
  const handle = "handle.c";
  const thread = "thread.c";
  function threadControl(op) {
    let body=handler(thread,op);
    if (op==="suspend_thread") {
      const suspend="        else reply->count = suspend_thread( thread );";
      indexOf(body,suspend);
      body=body.replace(suspend,"        else if (thread == current) set_error( STATUS_NOT_SUPPORTED );\n"+suspend);
    }
    // Return the resolved object identity to the broker while Wine still
    // holds its reference. Only the previous count is copied to the guest.
    const release="        release_object( thread );";
    indexOf(body,release);
    return body.replace(release,[
      "        result[1] = thread->id;",
      "        result[2] = thread->process->id;",
      "        result[3] = !!is_thread_suspended( thread );",
      release,
    ].join("\n"));
  }
  const process = "process.c";
  function processControl(op) {
    const body=handler(process,op);
    const release="        release_object( process );";
    indexOf(body,release);
    return body.replace(release,"        result[0] = process->id;\n"+release);
  }
  // Keep Wine's constructors and lifetime rules. A Worker endpoint replaces
  // Unix file descriptors; this console profile accepts default security only.
  function omit(text, first, after) {
    const start = indexOf(text, first);
    return text.slice(0, start) + text.slice(indexOf(text, after, start));
  }
  let newProcess = functions(process, "create_process");
  newProcess = omit(newProcess, "    if (sd &&", "    if (!(process->id");
  newProcess = omit(newProcess, "    if (!(process->msg_fd", "    if (!(process->sync");
  newProcess = omit(newProcess, "        process->token = token_create_admin", "        process->affinity");
  newProcess = omit(newProcess, "        obj_handle_t std_handles", "        process->parent_id");
  // Pipe, console, and section handles have their own broker namespaces.
  // With an explicit list never add handles from unlisted startup fields.
  newProcess = newProcess.replace("handles, handle_count, std_handles );",
    "handles, handle_count, (const obj_handle_t[3]){0} );");
  newProcess = omit(newProcess, "        /* Note:", "        process->affinity");
  newProcess = newProcess.replaceAll(" || !process->token", "");
  newProcess = omit(newProcess, "    process->session_id = token_get_session_id", "    return process;");
  newProcess = omit(newProcess, "    /* if we failed to start", "    return NULL;");
  // Root Workers do not go through Wine's init_process request.
  newProcess = newProcess.replace("    return process;",
    "    process->start_time = current_time;\n    init_guest_process((struct guest_process *)process);\n    return process;");
  let newThread = functions(thread, "create_thread");
  newThread = newThread.replace("    init_thread_structure( thread );",
    "    init_thread_structure( thread );\n    thread->guest_dpi_context = 0;\n    thread->guest_user_time = 0;\n"+
    "    thread->guest_cycles = 0;\n    thread->guest_execution_state = 0;");
  newThread = omit(newThread, "    struct desktop *desktop;", "    struct thread *thread;");
  newThread = omit(newThread, "    int request_pipe", "    if (process->is_terminating)");
  newThread = omit(newThread, "    if (sd &&", "    if (!(thread->id");
  newThread = omit(newThread, "    if (!(thread->request_fd", "    if (!(thread->sync");
  newThread = omit(newThread, "    if (get_inproc_device_fd()", "    return thread;");
  // The caller supplies Worker endpoints, so there is no failed OS fd to close.
  newProcess = newProcess.replaceAll("close( fd );", "");
  newThread = newThread.replaceAll("close( fd );", "");
  // Adapt the Unix fd intake and omit startup attributes outside the console profile.
  let createRequest = handler(process, "new_process");
  createRequest = omit(createRequest, "    int socket_fd =", "    if (req->parent_process)");
  createRequest = createRequest.replace(
    "    if (req->parent_process)",
    "    int socket_fd = -1;\n    const obj_handle_t *handles = req->handles_size ? inherited_handles : NULL;\n    if (req->parent_process)",
  );
  createRequest = omit(createRequest, "    /* If a job", "    /* build the startup info");
  createRequest = omit(createRequest, "    info_ptr =", "    if (!(process = create_process");
  createRequest = omit(createRequest, "    job = parent->job;", "    info->process =");
  createRequest = createRequest.replaceAll(
    "struct object_params params;",
    "struct object_params params = {0};",
  );
  createRequest = createRequest.replaceAll("close( socket_fd );", "");
  let threadRequest = handler(thread, "new_thread");
  threadRequest = threadRequest.replaceAll("thread_get_inflight_fd( current, req->request_fd )", "-1");
  threadRequest = omit(threadRequest, "    else if (request_fd == -1", "    else if (!(get_handle_access");
  threadRequest = omit(
    threadRequest,
    "    if (!get_req_object_attributes",
    "    if ((thread = create_thread",
  );
  threadRequest = threadRequest.replaceAll(
    "struct object_params params;",
    "struct object_params params = {0};",
  );
  threadRequest = threadRequest
    .replaceAll("if (request_fd != -1) close( request_fd );", "")
    .replaceAll("close( request_fd );", "");
  const completion = segment("completion.c", "static const WCHAR completion_name[]", "/* create a completion */")
    .replace(/^static void completion(?:_wait)?_dump\([^;{]+\);\n/gm,"")
    .replace(/^    \.dump[^\n]+\n/gm,"")
    .replace(/static void completion(?:_wait)?_dump\([^;{]+\)\n\{[^}]+\}\n/g,"")
    .replace("    struct   list queue_entry;","    struct   list queue_entry;\n    struct wait_completion_packet *packet;")
    .replace("alloc_handle( current->process, wait,","alloc_handle_no_access_check( current->process, wait,")
    .replaceAll("free( wait->msg );","dispose_completion_message( wait->msg );")
    .replace("free( tmp );","dispose_completion_message( tmp );")
    .replace("    list_remove( &msg->queue_entry );","    list_remove( &msg->queue_entry );\n    mark_completion_dequeued( msg );")
    .replace("    if (completion->obj.handle_count != 1) return 1;",
             "    if (completion->obj.handle_count != 1) return 1;\n    cancel_port_wait_packets( completion );");
  const completionFunction = indexOf(completion, "\nvoid add_completion(");
  const completionSubmit = indexOf(completion, "    struct completion_wait *wait;\n\n    if (!msg)", completionFunction);
  const completionQueue = indexOf(completion, "    list_add_tail( &completion->queue", completionSubmit);
  const queueCompletion = [
    completion.slice(0,completionFunction),
    "static void queue_completion_message(struct completion *completion,struct comp_msg *msg)",
    "{", "    struct completion_wait *wait;",
    completion.slice(completionQueue),
    completion.slice(completionFunction,completionSubmit),
    completion.slice(completionSubmit,completionQueue).replace("    struct completion_wait *wait;\n",""),
    "    queue_completion_message(completion,msg);", "}",
  ].join("\n");
  const parts = [
    /^#define LOW_REALTIME_PRIORITY +\d+/m.exec(readText(join(wine, "include/ddk/wdm.h")))[0],
    segment("fd.c", "struct timeout_user\n", "struct _KUSER_SHARED_DATA *user_shared_data"),
    functions("fd.c", "add_timeout_user", "remove_timeout_user", "get_next_timeout"),
    struct(process, "startup_info"),
    struct(thread, "thread_wait"),
    struct(thread, "context"),
    functions("object.c", "alloc_object", "grab_object", "free_object", "release_object", "get_obj_sync"),
    segment(handle, "struct handle_entry\n", "static void handle_table_dump"),
    functions(handle, "handle_table_destroy"),
    "static const struct object_ops handle_table_ops = { .size = sizeof(struct handle_table), .type = &no_type, .destroy = handle_table_destroy };",
    functions(
      handle,
      "get_handle_table_count",
      "alloc_handle_table",
      "close_process_handles",
      "grow_handle_table",
      "alloc_entry",
      "alloc_handle_entry",
      "get_handle",
      "shrink_handle_table",
      "inherit_handle",
      "copy_handle_table",
      "close_handle",
      "get_magic_handle",
      "get_handle_obj",
      "get_handle_access",
      "set_handle_flags",
      "alloc_handle_no_access_check",
    ),
    segment(process, "struct ptid_entry\n", "/* return the main thread"),
    functions(
      thread,
      "init_thread_structure",
      "is_thread_suspended",
      "add_queue",
      "remove_queue",
      "get_wait_queue_thread",
      "make_wait_abandoned",
      "object_sync_satisfied",
      "object_sync_remove_queue",
      "object_sync_add_queue",
      "object_sync_signaled",
      "signal_sync",
      "reset_sync",
      "end_wait",
      "wait_on",
      "check_wait",
      "wake_thread",
      "thread_timeout",
      "wait_on_handles",
      "signal_object",
      "select_on",
      "resume_thread",
    ),
    functions(thread,"suspend_thread").replace("        if (!is_thread_suspended( thread )) stop_thread( thread );\n",""),
    functions(thread,"wake_up").replace(/\n}$/, "\n    notify_wait_packets( obj );\n    complete_warp_batches( obj );\n}"),
    struct("event.c", "event_sync"),
    functions("event.c", "event_sync_signaled", "event_sync_satisfied", "event_sync_signal"),
    "static const struct object_ops event_sync_ops = { .size = sizeof(struct event_sync), .type = &no_type, .signaled=event_sync_signaled, .satisfied=event_sync_satisfied, .signal=event_sync_signal, .add_queue=add_queue, .remove_queue=remove_queue };",
    functions("event.c", "create_server_internal_sync", "create_internal_sync"),
    segment(process, "static const WCHAR process_name[]", "\n};")+"\n};",
    segment(thread, "static const WCHAR thread_name[]", "\n};")+"\n};",
    segment("event.c", "static const WCHAR event_name[]", "struct event_sync"),
    struct("event.c", "event"),
    struct("event.c", "event_init_data"),
    "static const struct object_ops event_ops;",
    "static struct object *create_event_sync(int manual, int initial) { return create_internal_sync(manual, initial); }",
    functions("event.c", "event_init", "event_get_sync", "event_destroy", "event_signal", "get_event_obj", "set_event", "reset_event"),
    "static const struct object_ops event_ops = { .size=sizeof(struct event), .type=&event_type, .init=event_init, .signal=event_signal, .get_sync=event_get_sync, .destroy=destroy_guest_event };",
    segment("timer.c", "static const WCHAR timer_name[]", "static void timer_dump(")
      .replace(/\bstruct timer\b/g,"struct waitable_timer"),
    "static const struct object_ops timer_ops;",
    functions("timer.c", "timer_callback", "cancel_timer", "set_timer", "timer_init", "timer_get_sync", "timer_destroy")
      .replace(/    \/\* queue an APC \*\/[\s\S]*?(?=    if \(timer->period\))/, "")
      .replace(/    if \(timer->thread\)\n    \{[^}]*\}\n/, "")
      .replace("    if (callback) timer->thread = (struct thread *)grab_object( current );\n", "")
      // A delayed browser worker need only signal once for elapsed periods.
      .replace("if (timer->when > 0) timer->when = -monotonic_time;",
               "if (timer->when > 0 || -timer->when < monotonic_time) timer->when = -monotonic_time;")
      .replace(/\bstruct timer\b/g,"struct waitable_timer")
      .replace(/\b(timer_callback|set_timer|cancel_timer)\b/g,"waitable_$1"),
    "static const struct object_ops timer_ops = { .size=sizeof(struct waitable_timer), .type=&timer_type, .init=timer_init, .get_sync=timer_get_sync, .destroy=destroy_guest_timer };",
    segment("object.c", "static const WCHAR completion_reserve_name[]", "struct type_descr apc_reserve_type"),
    struct("object.c", "reserve"),
    segment("object.c", "struct type_descr completion_reserve_type =", "\n};")+"\n};",
    struct("object.c", "reserve_init_data"),
    functions("object.c", "reserve_init"),
    "static const struct object_ops completion_reserve_ops = { .size=sizeof(struct reserve), .type=&completion_reserve_type, .init=reserve_init };",
    functions("object.c", "get_completion_reserve_obj"),
    queueCompletion,
    handler("completion.c", "add_completion"),
    handler("completion.c", "remove_completion").replace("free( msg );","dispose_completion_message( msg );"),
    handler("completion.c", "get_thread_completion").replace("free( msg );","dispose_completion_message( msg );"),
    segment("alpc.c", "static const WCHAR alpc_port_name[]", "static void alpc_port_dump")
      .replace("    mem_size_t               max_msg_len;", [
        "    mem_size_t               max_msg_len;",
        "    struct list name_entry,pending_entry,pending,messages,calls;",
        "    unsigned int name_chars,message_count,connection_id,sequence,reply_to;",
        "    unsigned int allow_identification;",
        "    WCHAR *name;",
        "    struct object *ready;",
        "    struct alpc_port *peer,*listener,*parent;",
        "    struct list children,child_entry;",
        "    uint64_t context;",
      ].join("\n")),
    functions("alpc.c", "alpc_port_init"),
    segment("mutex.c", "static const WCHAR mutex_name[]", "struct mutex_sync"),
    struct("mutex.c", "mutex_sync"),
    "static const struct object_ops mutex_sync_ops;",
    functions("mutex.c", "do_grab", "do_release", "mutex_sync_signaled", "mutex_sync_satisfied", "mutex_sync_destroy"),
    "static const struct object_ops mutex_sync_ops = { .size=sizeof(struct mutex_sync), .type=&no_type, .signaled=mutex_sync_signaled, .satisfied=mutex_sync_satisfied, .add_queue=add_queue, .remove_queue=remove_queue, .destroy=mutex_sync_destroy };",
    struct("mutex.c", "mutex"),
    struct("mutex.c", "mutex_init_data"),
    "static const struct object_ops mutex_ops;",
    "static struct object *create_mutex_sync(int owned) { struct mutex_sync *sync=alloc_object(&mutex_sync_ops); if (!sync) return NULL; if (owned) do_grab(sync,current); return &sync->obj; }",
    functions("mutex.c", "mutex_init", "mutex_get_sync", "mutex_signal", "mutex_destroy", "abandon_mutexes"),
    "static const struct object_ops mutex_ops = { .size=sizeof(struct mutex), .type=&mutex_type, .init=mutex_init, .get_sync=mutex_get_sync, .signal=mutex_signal, .destroy=destroy_guest_mutant };",
    segment("semaphore.c", "static const WCHAR semaphore_name[]", "struct semaphore_sync"),
    struct("semaphore.c", "semaphore_sync"),
    "static const struct object_ops semaphore_sync_ops;",
    functions("semaphore.c", "release_semaphore", "semaphore_sync_signaled", "semaphore_sync_satisfied"),
    "static const struct object_ops semaphore_sync_ops = { .size=sizeof(struct semaphore_sync), .type=&no_type, .signaled=semaphore_sync_signaled, .satisfied=semaphore_sync_satisfied, .add_queue=add_queue, .remove_queue=remove_queue };",
    struct("semaphore.c", "semaphore"),
    struct("semaphore.c", "semaphore_init_data"),
    "static const struct object_ops semaphore_ops;",
    "static struct object *create_semaphore_sync(unsigned count,unsigned max) { struct semaphore_sync *sem=alloc_object(&semaphore_sync_ops); if (!sem) return NULL; sem->count=count; sem->max=max; return &sem->obj; }",
    functions("semaphore.c", "semaphore_init", "semaphore_get_sync", "semaphore_signal", "semaphore_destroy"),
    "static const struct object_ops semaphore_ops = { .size=sizeof(struct semaphore), .type=&semaphore_type, .init=semaphore_init, .get_sync=semaphore_get_sync, .signal=semaphore_signal, .destroy=destroy_guest_semaphore };",
    functions(thread, "thread_get_sync", "get_thread_from_handle"),
    functions(
      process,
      "process_get_sync",
      "startup_info_get_sync",
      "startup_info_destroy",
      "get_process_from_handle",
      "get_process_first_thread",
      "set_process_startup_state",
      "terminate_process",
      "add_process_thread",
      "remove_process_thread",
    ),
    functions(thread, "get_thread_from_id", "get_effective_thread_priority", "kill_thread", "thread_destroy"),
    segment(thread, "unsigned int set_thread_priority(", "void set_thread_disable_boost(")
      .replace("    if (thread->state == RUNNING && thread->unix_tid != -1) apply_thread_priority( thread );\n", ""),
    // Keep Wine's process membership, nested jobs, wait state, completion
    // notifications and last-handle termination in the same object server.
    segment(process,"static const WCHAR job_name[]","struct ptid_entry\n")
      .replace(/^static void job_dump\([^\n]*;\n/m,"")
      .replace(/^    \.dump + = job_dump,\n/m,"")
      .replace(/^static void job_dump\([^;]*?\n\{.*?^\}\n/ms,"")
      .replace(".destroy      = job_destroy,", ".destroy      = destroy_guest_job,")
      .replace("    int                  terminating;", "    unsigned int ui_limits,active_limit;\n    uint64_t process_memory_limit;\n    int                  terminating;")
      .replace("    job->limit_flags = 0;", "    job->ui_limits = job->active_limit = job->process_memory_limit = 0;\n    job->limit_flags = 0;")
      .replace("terminate_process( process, NULL, exit_code );","terminate_job_process( process, exit_code );"),
    handler(process,"assign_job"),
    handler(process,"process_in_job").replace("PROCESS_QUERY_INFORMATION","PROCESS_QUERY_LIMITED_INFORMATION"),
    handler(process,"terminate_job"),
    handler(process,"set_job_completion_port"),
    functions(process, "process_destroy", "process_killed", "get_process_from_id"),
    functions(process, "set_process_base_priority", "set_process_priority"),
    newProcess,
    newThread,
    threadRequest,
    createRequest.replaceAll(
      "alloc_handle( current->process, info,",
      "alloc_handle_no_access_check( current->process, info,",
    ),
    handler(process, "get_new_process_info"),
    handler(handle, "compare_objects"),
    handler(process, "get_process_info"),
    handler(process, "terminate_process"),
    handler(thread, "terminate_thread"),
    handler(thread, "get_thread_info"),
    threadControl("resume_thread"),
    threadControl("suspend_thread"),
    processControl("suspend_process"),
    processControl("resume_process"),
    handler(handle, "close_handle"),
  ];
  writeFileSync(join(work, "wine-server.inc"), parts.join("\n"));
  generateGui(wine, work, segment, struct, functions, handler);
  runCommand([
    zig,
    "cc",
    "-target",
    "wasm32-wasi",
    "-O2",
    "-s",
    "-DNDEBUG",
    "-mexec-model=reactor",
    "-fshort-wchar",
    "-DWINE_UNIX_LIB",
    "-D__WINESRC__",
    "-I",
    work,
    "-I",
    join(wine, "include"),
    "-I",
    server,
    "-I",
    import.meta.dirname,
    join(import.meta.dirname, "server.c"),
    join(server, "region.c"),
    "-o",
    output,
  ]);
}
