/* Code shared with wow64Module in browser/run.js. Only guest i386
 * addresses cross this call. No 64-bit module is a valid lookup result. */
enum wow64_module_request {
    WOW_MODULE_FIND, WOW_MODULE_LOAD, WOW_MODULE_PROC, WOW_MODULE_PATH,
    WOW_MODULE_FREE, WOW_MODULE_NO_THREAD_CALLS, WOW_MODULE_BOOT,
    WOW_MODULE_NEXT, WOW_MODULE_ENTRY, WOW_MODULE_INITIALIZED,
    WOW_MODULE_UNLOAD_NEXT, WOW_MODULE_RELEASE, WOW_MODULE_DETACH_ENTRY,
    WOW_MODULE_NOTIFY, WOW_MODULE_FIND_EX
};
