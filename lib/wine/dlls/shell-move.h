/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Filesystem MoveItem for Wine's IFileOperation. The guest's atomic
 * MoveFileExW is the authority for sharing, replacement and volume checks.
 * No host shell, recycle bin, ACL provider or directory merge is involved. */
static const GUID shell_ifileoperation={0x947aab5f,0x0a5c,0x4c13,{0xb4,0xd6,0x4b,0xf7,0x83,0x6f,0xc9,0xf8}};
static WCHAR *shell_move_strdup(const WCHAR *name)
{
    UINT len=shell_strlen(name);
    WCHAR *copy=shell_item_task_alloc((len+1)*sizeof(*copy));
    return copy ? shell_strcpy(copy,name) : NULL;
}

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#define calloc(n,size) HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,(n)*(size))
#define free(ptr) HeapFree(GetProcessHeap(),0,(ptr))
#include "wine-shell-queue.inc"

static HRESULT shell_move_file(struct file_operation *operation,struct copy_engine_operation *op,
                               struct notify_move_item_param *p)
{
    WCHAR *source=NULL,*folder=NULL;
    HRESULT hr=IShellItem_GetDisplayName(p->item,SIGDN_FILESYSPATH,&source);
    if (FAILED(hr)) return hr;
    hr=IShellItem_GetDisplayName(op->folder,SIGDN_FILESYSPATH,&folder);
    if (FAILED(hr)) goto done;
    if (!shell_absolute_path(source) || !shell_absolute_path(folder)) {
        hr=E_INVALIDARG;
        goto done;
    }
    const WCHAR *name=op->name;
    if (!*name) {
        name=source;
        for (const WCHAR *it=source;*it;it++) if (*it=='\\') name=it+1;
    }
    for (const WCHAR *it=name;*it;it++) {
        if (*it=='\\' || *it=='/' || *it==':') {
            hr=HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
            goto done;
        }
    }
    UINT n=shell_strlen(folder);
    WCHAR path[MAX_PATH];
    BOOL separator=folder[n-1]!='\\';
    if (n+separator+shell_strlen(name)>=MAX_PATH) {
        hr=HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
        goto done;
    }
    shell_strcpy(path,folder);
    if (separator) path[n++]='\\';
    shell_strcpy(path+n,name);
    if (!*name || !shell_absolute_path(path)) {
        hr=HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
        goto done;
    }
    BOOL directory;
    if (FAILED(hr=shell_item_stat(source,&directory))) goto done;
    if (directory) { hr=E_NOTIMPL; goto done; }
    if (FAILED(hr=shell_item_stat(folder,&directory))) goto done;
    if (!directory) { hr=HRESULT_FROM_WIN32(ERROR_DIRECTORY); goto done; }

    /* A collision that needs UI or a unique name must not overwrite data. */
    DWORD flags=(operation->flags&FOF_NOCONFIRMATION) && !(operation->flags&FOF_RENAMEONCOLLISION)
        ? MOVEFILE_REPLACE_EXISTING : 0;
    if (!MoveFileExW(source,path,flags)) hr=HRESULT_FROM_WIN32(GetLastError());
    else hr=SHCreateItemFromParsingName(path,NULL,&shell_ishellitem,(void **)&p->new_item);
done:
    shell_item_task_free(folder);
    shell_item_task_free(source);
    return hr;
}

static HRESULT perform_file_operations(struct file_operation *operation)
{
    struct copy_engine_operation *op;
    operation->aborted=FALSE;
    HRESULT hr=file_operation_notify(operation,NULL,FALSE,NULL,notify_start_operations);
    if (FAILED(hr)) { operation->aborted=TRUE; return hr; }
    unsigned total=list_count(&operation->ops);
    set_file_operation_progress(operation,total,0);
    file_operation_notify(operation,NULL,FALSE,NULL,notify_reset_timer);
    LIST_FOR_EACH_ENTRY(op,&operation->ops,struct copy_engine_operation,entry) {
        struct notify_move_item_param p={0};
        hr=SHCreateItemFromIDList(op->item_pidl,&shell_ishellitem,(void **)&p.item);
        if (SUCCEEDED(hr)) {
            hr=file_operation_notify(operation,op,FALSE,&p,notify_pre_move_item);
            if (SUCCEEDED(hr)) {
                p.result=shell_move_file(operation,op,&p);
                hr=file_operation_notify(operation,op,TRUE,&p,notify_post_move_item);
                if (SUCCEEDED(hr)) hr=p.result;
            }
            if (p.new_item) IShellItem_Release(p.new_item);
            IShellItem_Release(p.item);
        }
        set_file_operation_progress(operation,total,operation->progress_sofar+1);
        if (FAILED(hr)) {
            operation->aborted=TRUE;
            if (operation->flags&FOFX_EARLYFAILURE) break;
            hr=S_OK;
        }
    }
    file_operation_notify(operation,NULL,FALSE,NULL,notify_finish_operations);
    return hr;
}
#include "wine-shell-operation.inc"
#undef free
#undef calloc
#undef FIXME
#undef WARN
#undef TRACE

static HRESULT WINAPI shell_class_query(IClassFactory *factory,REFIID iid,void **out)
{
    static const GUID iclassfactory={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    if (!out) return E_POINTER;
    *out=NULL;
    if (!shell_is_equal_id(iid,&shell_iunknown) && !shell_is_equal_id(iid,&iclassfactory))
        return E_NOINTERFACE;
    *out=factory;
    return S_OK;
}
static ULONG WINAPI shell_class_addref(IClassFactory *factory) { return 2; }
static ULONG WINAPI shell_class_release(IClassFactory *factory) { return 1; }
static HRESULT WINAPI shell_class_create(IClassFactory *factory,IUnknown *outer,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    return IFileOperation_Constructor(NULL,iid,out);
}
static HRESULT WINAPI shell_class_lock(IClassFactory *factory,BOOL lock) { return S_OK; }
HRESULT WINAPI DllGetClassObject(REFCLSID clsid,REFIID iid,void **out)
{
    static const CLSID file_operation={0x3ad05575,0x8857,0x4850,{0x92,0x77,0x11,0xb8,0x5b,0xdb,0x8e,0x09}};
    static IClassFactoryVtbl methods={
        shell_class_query,shell_class_addref,shell_class_release,shell_class_create,shell_class_lock,
    };
    static IClassFactory factory={&methods};
    if (!out) return E_POINTER;
    *out=NULL;
    if (!shell_is_equal_id(clsid,&file_operation)) return CLASS_E_CLASSNOTAVAILABLE;
    return shell_class_query(&factory,iid,out);
}
HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }
