/* COM acceptance is deliberately reentrant. Assert that callbacks run
 * with a consistent view of the selection on the original caller's STA. */
static DWORD thread,events_ref,changes,changed,selections,oks,types_seen,blocked,overwrites;
static BOOL multi,close_at_folder;

static ULONG WINAPI events_add(IFileDialogEvents *events) { return ++events_ref; }
static ULONG WINAPI events_drop(IFileDialogEvents *events) { return --events_ref; }
static HRESULT WINAPI events_query(IFileDialogEvents *events,REFIID iid,void **out)
{
    *out=events;
    events_add(events);
    return S_OK;
}
static DWORD count_items(IFileDialog *dlg,BOOL results)
{
    IShellItemArray *items=NULL;
    DWORD count=0;
    IFileOpenDialog *open=(IFileOpenDialog *)dlg;
    HRESULT hr=results ? IFileOpenDialog_GetResults(open,&items) : IFileOpenDialog_GetSelectedItems(open,&items);
    if (hr==E_FAIL && !items) return 0;
    CHECK(hr==S_OK && items && IShellItemArray_GetCount(items,&count)==S_OK,80);
    IShellItemArray_Release(items);
    return count;
}
static HRESULT WINAPI file_ok(IFileDialogEvents *events,IFileDialog *dlg)
{
    CHECK(thread==GetCurrentThreadId() && selections && changed,81);
    ++oks;
    if (multi) {
        CHECK(count_items(dlg,TRUE)==3 && count_items(dlg,FALSE)==3,82);
        IShellItem *current;
        CHECK(IFileDialog_GetCurrentSelection(dlg,&current)==S_OK && current,83);
        IShellItem_Release(current);
        return oks==1 ? S_FALSE : S_OK;
    }
    return S_OK;
}
static HRESULT WINAPI folder_changing(IFileDialogEvents *events,IFileDialog *dlg,IShellItem *next)
{
    CHECK(thread==GetCurrentThreadId() && types_seen,84);
    if (!changes++) {
        IShellItem *before=NULL;
        CHECK(IFileDialog_GetFolder(dlg,&before)==E_FAIL && !before,85);
    }
    LPWSTR name=NULL;
    CHECK(IShellItem_GetDisplayName(next,SIGDN_FILESYSPATH,&name)==S_OK,86);
    BOOL refuse=multi && same(name,L"C:\\Sample\\Documents");
    CoTaskMemFree(name);
    if (refuse) { ++blocked;return S_FALSE; }
    return E_NOTIMPL;
}
static HRESULT WINAPI folder_changed(IFileDialogEvents *events,IFileDialog *dlg)
{
    CHECK(changes>changed,87);
    ++changed;
    IShellItem *item;
    CHECK(IFileDialog_GetFolder(dlg,&item)==S_OK && item,88);
    IShellItem_Release(item);
    if (close_at_folder) CHECK(IFileDialog_Close(dlg,E_ABORT)==S_OK,89);
    return S_OK;
}
static HRESULT WINAPI selection_changed(IFileDialogEvents *events,IFileDialog *dlg)
{
    CHECK(changed && thread==GetCurrentThreadId(),90);
    ++selections;
    if (multi) {
        CHECK(!count_items(dlg,TRUE),91);
        if (count_items(dlg,FALSE)==3) ++selections;
    }
    return S_OK;
}
static HRESULT WINAPI share_violated(IFileDialogEvents *events,IFileDialog *dlg,IShellItem *item,
                                    FDE_SHAREVIOLATION_RESPONSE *response)
{ return E_NOTIMPL; }
static HRESULT WINAPI type_changed(IFileDialogEvents *events,IFileDialog *dlg)
{
    UINT index=0;
    CHECK(IFileDialog_GetFileTypeIndex(dlg,&index)==S_OK && index==types_seen+1,92);
    ++types_seen;
    return S_OK;
}
static HRESULT WINAPI overwritten(IFileDialogEvents *events,IFileDialog *dlg,IShellItem *item,
                                 FDE_OVERWRITE_RESPONSE *response)
{
    CHECK(!multi && item && *response==FDEOR_DEFAULT,93);
    ++overwrites;
    if (overwrites==1) *response=FDEOR_REFUSE;
    return S_OK;
}
static IFileDialogEventsVtbl events_vtable={
    events_query,events_add,events_drop,file_ok,folder_changing,folder_changed,selection_changed,
    share_violated,type_changed,overwritten
};
static IFileDialogEvents events={&events_vtable};

static HRESULT show_events(IFileDialog *dlg,HWND owner,BOOL many,BOOL close)
{
    DWORD cookie;
    thread=GetCurrentThreadId();
    multi=many;
    close_at_folder=close;
    changes=changed=selections=oks=types_seen=blocked=overwrites=0;
    CHECK(IFileDialog_Advise(dlg,&events,&cookie)==S_OK,94);
    HRESULT hr=IFileDialog_Show(dlg,owner);
    CHECK(IFileDialog_Unadvise(dlg,cookie)==S_OK && !events_ref,95);
    if (close) CHECK(hr==E_ABORT && !oks && changed,96);
    else if (many) CHECK(oks==2 && types_seen==2 && blocked==1 && changed==2 && selections>=3,97);
    else CHECK(oks==1 && overwrites==3,98);
    return hr;
}
