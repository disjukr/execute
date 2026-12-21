/* Observe only the fixture's own IShellItems. Keep paths and names out
 * of the event log. The fixture never opens or writes a selected file. */
static ULONG WINAPI sink_add(IFileDialogEvents *self) { return 2; }
static ULONG WINAPI sink_release(IFileDialogEvents *self) { return 1; }
static HRESULT WINAPI sink_query(IFileDialogEvents *self,REFIID id,void **out)
{
    *out=NULL;
    if (!IsEqualIID(id,&IID_IUnknown) && !IsEqualIID(id,&IID_IFileDialogEvents)) return E_NOINTERFACE;
    *out=self;
    sink_add(self);
    return S_OK;
}

static void event_state(const char *event,IFileDialog *dlg)
{
    UINT type=0;
    IShellItem *folder=NULL,*current=NULL,*result=NULL;
    IFileOpenDialog *open=NULL;
    DWORD selected=0,results=0;
    IShellItemArray *items=NULL;
    HRESULT a=IFileDialog_GetFolder(dlg,&folder);
    HRESULT b=IFileDialog_GetCurrentSelection(dlg,&current);
    HRESULT c=IFileDialog_GetResult(dlg,&result);
    HRESULT s=E_NOINTERFACE,r=E_NOINTERFACE;
    IFileDialog_GetFileTypeIndex(dlg,&type);
    if (SUCCEEDED(IFileDialog_QueryInterface(dlg,&IID_IFileOpenDialog,(void **)&open))) {
        s=IFileOpenDialog_GetSelectedItems(open,&items);
        if (items) {
            IShellItemArray_GetCount(items,&selected);
            IShellItemArray_Release(items);
            items=NULL;
        }
        r=IFileOpenDialog_GetResults(open,&items);
        if (items) {
            IShellItemArray_GetCount(items,&results);
            IShellItemArray_Release(items);
        }
        IFileOpenDialog_Release(open);
    }
    if (folder) IShellItem_Release(folder);
    if (current) IShellItem_Release(current);
    if (result) IShellItem_Release(result);
    printf("event %s %s type=%u folder=%lx current=%lx result=%lx selected=%lx/%lu results=%lx/%lu\n",
        name,event,type,a,b,c,s,selected,r,results);
    fflush(stdout);
}

static HRESULT WINAPI file_ok(IFileDialogEvents *self,IFileDialog *dlg)
{
    event_state("ok",dlg);
    return S_FALSE; /* veto: the same dialog should stay open */
}
static HRESULT WINAPI folder_changing(IFileDialogEvents *self,IFileDialog *dlg,IShellItem *item)
{
    event_state("changing",dlg);
    return S_OK;
}
static HRESULT WINAPI folder_change(IFileDialogEvents *self,IFileDialog *dlg)
{
    event_state("folder",dlg);
    return S_OK;
}
static HRESULT WINAPI selection_change(IFileDialogEvents *self,IFileDialog *dlg)
{
    event_state("selection",dlg);
    return S_OK;
}
static HRESULT WINAPI sharing(IFileDialogEvents *self,IFileDialog *dlg,IShellItem *item,FDE_SHAREVIOLATION_RESPONSE *response)
{
    *response=FDESVR_DEFAULT;
    return S_OK;
}
static HRESULT WINAPI type_change(IFileDialogEvents *self,IFileDialog *dlg)
{
    event_state("type",dlg);
    return S_OK;
}
static HRESULT WINAPI overwrite(IFileDialogEvents *self,IFileDialog *dlg,IShellItem *item,FDE_OVERWRITE_RESPONSE *response)
{
    event_state("overwrite",dlg);
    *response=FDEOR_ACCEPT; /* no write follows, and OnFileOk vetoes */
    return S_OK;
}
static IFileDialogEventsVtbl event_vtable={
    sink_query,sink_add,sink_release,file_ok,folder_changing,folder_change,selection_change,sharing,type_change,overwrite
};
static IFileDialogEvents events={&event_vtable};

static void CALLBACK exercise(HWND unused,UINT message,UINT_PTR id,DWORD now)
{
    static unsigned step;
    if (!window || !IsWindowVisible(window)) return;
    if (now-started>6000) {
        KillTimer(NULL,id);
        PostMessageW(window,WM_COMMAND,IDCANCEL,(LPARAM)GetDlgItem(window,IDCANCEL));
        return;
    }
    switch (step++) {
    case 0:
        check(IFileDialog_SetFileTypeIndex(dialog,2));
        break;
    case 1:
        check(IFileDialog_SetFileName(dialog,L"\"README.txt\" \"Notes.txt\""));
        break;
    case 2:
        PostMessageW(window,WM_COMMAND,IDOK,(LPARAM)GetDlgItem(window,IDOK));
        break;
    case 3:
        event_state("veto",dialog);
        KillTimer(NULL,id);
        captured=TRUE;
        PostMessageW(window,WM_COMMAND,IDCANCEL,(LPARAM)GetDlgItem(window,IDCANCEL));
        break;
    }
}
