/* The HWND owns the manager's initial reference. Its owner thread serializes
 * GetForWindow with WM_NCDESTROY; the lock separates different guest threads. */
static SRWLOCK dragdrop_windows_lock=SRWLOCK_INIT;
static struct core_dragdrop_manager *dragdrop_windows;

static struct core_dragdrop_manager *dragdrop_find_window(HWND hwnd)
{
    AcquireSRWLockShared(&dragdrop_windows_lock);
    struct core_dragdrop_manager *manager=dragdrop_windows;
    while (manager && manager->hwnd!=hwnd) manager=manager->next;
    ReleaseSRWLockShared(&dragdrop_windows_lock);
    return manager;
}

static void dragdrop_bind_window(struct core_dragdrop_manager *manager)
{
    AcquireSRWLockExclusive(&dragdrop_windows_lock);
    manager->next=dragdrop_windows;
    dragdrop_windows=manager;
    ReleaseSRWLockExclusive(&dragdrop_windows_lock);
}

static void WINAPI dragdrop_release_window(HWND hwnd)
{
    AcquireSRWLockExclusive(&dragdrop_windows_lock);
    struct core_dragdrop_manager **link=&dragdrop_windows;
    while (*link && (*link)->hwnd!=hwnd) link=&(*link)->next;
    struct core_dragdrop_manager *manager=*link;
    if (manager) *link=manager->next;
    ReleaseSRWLockExclusive(&dragdrop_windows_lock);
    if (manager) core_dragdrop_manager_Release(&manager->ICoreDragDropManager_iface);
}

static BOOL dragdrop_install_window_cleanup(void)
{
    typedef void (WINAPI *cleanup_fn)(HWND);
    HMODULE user=GetModuleHandleW(L"user32.dll");
    void (WINAPI *install)(cleanup_fn)=user ? (void *)GetProcAddress(user,"ExecuteSetWindowDragDropCleanup") : NULL;
    if (!install) return FALSE;
    install(dragdrop_release_window);
    return TRUE;
}
