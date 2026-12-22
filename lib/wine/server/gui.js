import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { readWords } from "../../build-tools.js";
// Compile the Wine USER handle, top-level window and message queue paths.

export function generateGui(wine, work, segment, struct, functions, handler) {
  const queue = "queue.c";
  const window = "window.c";
  const cls = "class.c";
  const nls = readFileSync(join(wine, "nls/l_intl.nls"));
  const words = readWords(nls);
  const lower = words[0] + words[words[0]];
  const casemap = words.slice(lower + 1, lower + words[lower]);
  const parts = [
    "static const unsigned short casemap[]={" + Array.from(casemap, String).join(",") + "};",
    functions("unicode.c", "to_lower", "memicmp_strW", "hash_strW"),
    segment("atom.c", "#define HASH_SIZE", "C_ASSERT"),
    "static struct atom_table atoms={.count=1}, window_property_atoms={.count=1};",
    "struct atom_table *get_global_atom_table(void) { return &window_property_atoms; }",
    "struct atom_table *get_user_atom_table(void) { return &atoms; }",
    functions(
      "atom.c",
      "get_atom_entry",
      "add_atom_entry",
      "get_int_atom_value",
      "find_atom_entry",
      "add_atom",
      "delete_atom",
      "find_atom",
      "grab_atom",
      "release_atom",
    ),
    segment(cls, "#define MAKE_WNDPROC", "struct window_class"),
    segment("user.c", "typedef volatile struct user_entry", "void free_process_user_handles"),
    struct(cls, "window_class"),
    functions(
      cls,
      "create_class",
      "find_class",
      "grab_class",
      "release_class",
      "is_desktop_class",
      "is_message_class",
      "get_class_fnid",
      "get_class_wndproc",
      "get_class_client_ptr",
      "integral_atom_name",
      "destroy_class",
      "destroy_process_classes",
    ),
    handler(cls, "create_class"),
    handler(cls, "destroy_class")
      .replace("set_win32_error( ERROR_CLASS_DOES_NOT_EXIST )", "set_error( 1411 )")
      .replace("set_win32_error( ERROR_CLASS_HAS_WINDOWS )", "set_error( 1412 )"),
    segment(window, "/* a window property */", "struct window\n"),
    struct(window, "window").replace(/\n};$/, "\n    uint64_t activation_order;\n    bool in_destroy; /* Execute USER lifecycle */\n    user_handle_t modal_child, modal_owner, modal_restore_focus;\n    bool dwm_dark, dwm_cloaked, restore_to_max;\n    bool dwm_no_transitions, dwm_rtl, dwm_disallow_peek, dwm_no_preview;\n    int dwm_margins[4];\n    unsigned dwm_corner, composition_targets[2], dwm_accent[4];\n    bool has_surface_geometry, frame_recorded, initial_size_pending, erase_background, ansi_control;\n    int frame_left, frame_top, frame_right, frame_bottom;\n    struct rectangle normal_placement;\n    struct guest_scrollbar *scrollbars;\n};"),
    segment(window, "#define PAINT_", "struct user_handle_array"),
    segment(queue, "#define QS_DRIVER", "#define WM_NCMOUSEFIRST"),
    segment(window, "#define WINPTR_TOP ", "static void window_dump( struct object *obj, int verbose )\n"),
    segment(queue, "enum message_kind", "/* list of processes"),
    ...["message_result", "message", "attachment", "thread_input", "timer"].map((n) => struct(queue, n)),
    struct(queue,"msg_queue").replace(/\n};$/, "\n    bool input_mark;\n};"),
    '#include "gui-platform.h"',
    functions(
      queue,
      "msg_queue_get_sync",
      "set_caret_window",
      "create_thread_input",
      "create_msg_queue",
      "init_thread_queue",
      "sync_input_keystate",
      "lock_input_keystate",
      "unlock_input_keystate",
      "get_queue_status",
      "is_queue_hung",
      "set_queue_bits",
      "clear_queue_bits",
      "inc_queue_paint_count",
      "get_message_defaults",
      "check_msg_filter",
      "match_window",
      "free_message",
      "remove_queue_message",
      "get_posted_message",
      "get_quit_message",
      "post_message",
      "empty_msg_list",
    ),
    functions(queue,"post_win_event"),
    functions(queue,"send_notify_message").replace("get_user_full_handle( win )", "win"),
    functions(queue,"post_message")
      .replace("void post_message( user_handle_t win,", "static void post_guest_to_thread( struct thread *thread, user_handle_t win,")
      .replace("    struct thread *thread = get_window_thread( win );\n","")
      .replace("    release_object( thread );\n",""),
    "static void timer_callback(void *private);",
    functions(queue,"set_next_timer","find_timer","timer_callback","link_timer","free_timer",
      "restart_timer","find_expired_timer","set_timer"),
    handler(queue,"set_win_timer"),
    handler(queue,"kill_win_timer"),
    handler(queue, "post_quit_message"),
    handler(queue, "set_queue_mask"),
    handler(queue, "get_queue_status"),
    handler(queue, "get_key_state"),
    handler(queue, "set_key_state"),
    functions(
      window,
      "is_desktop_window",
      "is_toplevel",
      "is_child",
      "get_window",
      "is_orphan_window",
    ),
    functions(window, "create_window").replace("    win->thread", "    win->activation_order = 0;\n    win->in_destroy = false;\n    win->modal_child = win->modal_owner = win->modal_restore_focus = 0;\n    win->dwm_dark = win->dwm_cloaked = false;\n    win->dwm_no_transitions = win->dwm_rtl = win->dwm_disallow_peek = win->dwm_no_preview = false;\n    win->dwm_corner = 0;\n    memset(win->dwm_margins, 0, sizeof(win->dwm_margins));\n    memset(win->dwm_accent, 0, sizeof(win->dwm_accent));\n    win->composition_targets[0] = win->composition_targets[1] = 0;\n    win->has_surface_geometry = win->frame_recorded = win->initial_size_pending = win->ansi_control = false;\n    win->frame_left = win->frame_top = win->frame_right = win->frame_bottom = 0;\n    win->scrollbars = NULL;\n    win->thread"),
    functions(
      window,
      "get_window_thread",
      "is_child_window",
      "make_window_foreground",
      "is_dpi_awareness_compatible",
      "inc_window_paint_count",
      "set_update_region",
      "validate_whole_window",
      "get_update_flags",
      "win_needs_repaint",
      "is_minimized",
      "is_topmost",
      "is_transparent",
      "is_visible",
      "validate_children",
      "get_next_window",
      "get_prev_window",
      "get_first_child",
      "get_last_child",
      "link_window",
      "get_desktop_window",
      "find_child_to_repaint",
      "find_window_to_repaint",
    ).replace("find_window_to_repaint( user_handle_t parent, struct thread *thread )",
               "guest_find_window_to_repaint( user_handle_t parent, struct thread *thread, int remove )")
      .replace(/^    win->paint_flags &= ~PAINT_INTERNAL;$/m,
        "    if (remove && (win->paint_flags & PAINT_INTERNAL)) {\n"+
        "        win->paint_flags &= ~PAINT_INTERNAL;\n        inc_window_paint_count(win, -1);\n    }"),
    functions(window,"set_parent_window")
      .replace(/        if \(is_desktop_window\( parent \)\) set_window_monitor_dpi\( win \);[\s\S]*?            update_pixel_format_flags\( win \);/, ""),
    handler(window, "create_window"),
    functions("object.c", "memdup"),
    handler(window, "set_window_text"),
    functions(window, "set_property", "remove_property", "get_property", "destroy_properties"),
    handler(window, "set_window_owner"),
    "static uint64_t window_activation_order;",
    functions(window, "is_layered", "is_window_transparent", "make_window_active",
      "fix_window_ex_style", "set_window_ex_style")
      .replace("    owner = win;", "    win->activation_order = ++window_activation_order;\n    owner = win;"),
    struct(queue, "rawinput_message"),
    struct(queue, "hotkey"),
    '#include "kbd.h"',
    segment(queue, "#define WM_NCMOUSEFIRST", "enum message_kind"),
    '#include "input-platform.h"',
    functions(
      queue,
      "alloc_hardware_message",
      "get_hardware_msg_bit",
      "get_unique_id",
      "filter_contains_hw_range",
      "find_mouse_message",
      "merge_mousewheel",
      "merge_mousemove",
      "merge_unique_message",
      "merge_message",
      "stop_key_repeat",
      "set_foreground_input",
      "is_current_process_foreground",
      "check_queue_input_window",
      "check_hw_message_filter",
      "set_input_key_state",
      "update_key_state",
      "update_desktop_key_state",
      "update_thread_input_key_state",
      "release_hardware_message",
      "queue_hotkey_message",
      "free_hotkeys",
      "find_hardware_message_window",
      "get_desktop_cursor_thread_input",
      "update_desktop_cursor_window",
      "update_desktop_cursor_pos",
      "get_rawinput_device_flags",
      "queue_hardware_message",
    )
      // Browser IME edits share the hardware FIFO with keys. Their message
      // numbers lie outside WM_KEYFIRST..WM_KEYLAST and the input method
      // has already chosen a document, so never reroute them on focus change.
      .replace("if (message >= WM_KEYFIRST && message <= WM_KEYLAST) return QS_KEY;",
        "if (message == WM_IME_CHAR || message == GUEST_TSF_MESSAGE) return QS_KEY;\n    $&")
      .replace("if (last < WM_NCMOUSEFIRST) return 0;",
        "if (first <= WM_IME_CHAR && last >= WM_IME_CHAR) return 1;\n"+
        "    if (first <= GUEST_TSF_MESSAGE && last >= GUEST_TSF_MESSAGE) return 1;\n    $&")
      .replace("if (input && !(win = input_shm->focus))",
        "if (msg->msg == WM_IME_CHAR || msg->msg == GUEST_TSF_MESSAGE) { win = msg->win; break; }\n        $&")
      // Wine updates the desktop before hotkey matching. Preserve the old
      // pressed bit for registrations which opt out of key repetition.
      .replace("queue_hotkey_message( struct desktop *desktop, struct message *msg )",
        "queue_hotkey_message( struct desktop *desktop, struct message *msg, int repeated )")
      .replace("update_desktop_key_state( desktop, msg->msg, msg->wparam );",
        "int repeated = msg->wparam < 256 && (desktop_shm->keystate[msg->wparam] & 0x80);\n    $&")
      .replace("queue_hotkey_message( desktop, msg )","queue_hotkey_message( desktop, msg, repeated )")
      .replace("msg->type      = MSG_POSTED;",
        "if (repeated && (hotkey->flags & MOD_NOREPEAT)) { free_message(msg); return 1; }\n    $&"),
    functions(queue,"get_foreground_thread")
      .replace("{","{\n    if (!current->process->rawinput_device_count) return NULL;"),
    // All GUI calls read queue->input in this server. No client caches the
    // shared memory address across a change of thread input.
    functions(queue,"assign_thread_input").replace("    invalidate_shared_object( old_input->shared );",""),
    functions(queue,"find_rawinput_device","rawmouse_init","rawkeyboard_init","queue_rawinput_message"),
    // Browser events belong to the process that owns the active guest
    // window. Registrations never extend to the host or other desktops.
    `static void dispatch_rawinput_message(struct desktop *desktop,const struct rawinput_message *input)
    {
        if (input->foreground->process==current->process)
            queue_rawinput_message(desktop,current->process,input);
    }`,
    functions(queue,
      "queue_mouse_message",
      "queue_keyboard_message",
      "get_hardware_message",
    ),
    handler(queue, "accept_hardware_message"),
    handler(queue, "set_foreground_window").replace("set_win32_error( ERROR_INVALID_WINDOW_HANDLE );",
      "set_error( STATUS_INVALID_HANDLE );"),
    handler(queue, "set_focus_window"),
    functions(queue,"set_cursor_pos","update_cursor_pos"),
    handler(queue, "set_capture_window"),
    handler(queue, "set_active_window"),
    handler(queue, "send_hardware_message"),
    functions(queue,"free_result","remove_result_from_sender","store_message_result",
      "result_timeout","alloc_message_result","reply_message"),
    handler(queue,"send_message")
      .replace("get_user_full_handle( req->win )","req->win")
      .replaceAll("get_req_data_size()","0").replaceAll("get_req_data()","NULL"),
    handler(queue,"get_message_reply").replaceAll("get_reply_max_size()","0"),
    functions(queue,"receive_message")
      .replace("    reply->total", "    if (msg->type != MSG_WINEVENT && msg->type != MSG_NOTIFY && msg->type != MSG_UNICODE) __builtin_trap();\n    reply->total")
      .replace("get_reply_max_size()", "sizeof(winevent_reply)")
      .replace("set_reply_data_ptr(", "receive_winevent_data("),
    handler(queue, "get_message").replace("find_window_to_repaint( get_win, current )",
      "guest_find_window_to_repaint( get_win, current, req->flags & PM_REMOVE )"),
    struct("clipboard.c","clip_format"),
    struct("clipboard.c","clipboard"),
    segment("clipboard.c", "#define HAS_FORMAT", "/* find a data format"),
    functions("clipboard.c","get_format","add_format","free_clipboard_formats",
      "add_listener","remove_listener","notify_listeners","release_clipboard"),
  ];
  // Invalidate worker snapshots for GetKeyState and GetForegroundWindow
  // when Wine mutates keys, changes input synchronization or activates a
  // different queue or HWND. Recheck these sites on Wine updates.
  let source=parts.join("\n");
  for (const statement of [
    "desktop->foreground_input = input;",
    "shared->active = get_user_full_handle( req->handle );",
    "shared->keystate_lock++;",
    "shared->keystate_lock--;",
    "shared->keystate[req->key & 0xff] &= ~0x40;",
    "update_key_state( shared->keystate, msg, wparam, 0 );",
    "update_key_state( shared->keystate, msg, wparam, 1 );",
  ]) {
    if (source.split(statement).length!==2) throw Error("Wine input state update changed at "+statement);
    source=source.replace(statement, statement+" transport_keys_changed();");
  }
  writeFileSync(join(work, "wine-gui.inc"), source);
}
