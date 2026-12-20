/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Wine uses the COM task allocator for shell memory. Use the loaded guest
 * COM allocator when available; the standalone port otherwise uses the
 * same process heap as Wine's default IMalloc without an allocator spy. */
typedef void *(WINAPI *task_alloc_fn)(SIZE_T);
typedef void (WINAPI *task_free_fn)(void *);

static void shell_allocator(task_alloc_fn *alloc, task_free_fn *release)
{
    *alloc = NULL;
    *release = NULL;
    DWORD error = GetLastError();
    HMODULE combase = GetModuleHandleW(L"combase.dll");
    if (combase) {
        *alloc = (task_alloc_fn)GetProcAddress(combase, "CoTaskMemAlloc");
        *release = (task_free_fn)GetProcAddress(combase, "CoTaskMemFree");
    }
    SetLastError(error);
}

static void *shell_item_task_alloc(SIZE_T bytes)
{
    task_alloc_fn alloc;
    task_free_fn release;
    shell_allocator(&alloc,&release);
    return alloc && release ? alloc(bytes) : HeapAlloc(GetProcessHeap(),0,bytes);
}

static void shell_item_task_free(void *value)
{
    if (!value) return;
    task_alloc_fn alloc;
    task_free_fn release;
    shell_allocator(&alloc,&release);
    if (alloc && release) release(value);
    else HeapFree(GetProcessHeap(),0,value);
}
