/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Filesystem part of Wine shell32/brsfolder.c. The workspace provider
 * owns the visible picker. A caller with an initialization callback also
 * gets a real guest HWND for its BFFM_* messages. */
#include "../file-dialog/picker-wire.h"

struct shell_browse {
    PCIDLIST_ABSOLUTE root;
    WCHAR folder[MAX_PATH];
    WCHAR *ok;
    BOOL enabled,cancel;
};

static PIDLIST_ABSOLUTE browse_folder_id(struct shell_browse *b,LPCWSTR path)
{
    PIDLIST_ABSOLUTE id=NULL;
    SFGAOF attrs=0;
    if (FAILED(SHParseDisplayName(path,NULL,&id,SFGAO_FOLDER,&attrs))) return NULL;
    if (!(attrs&SFGAO_FOLDER) ||
        (b->root && !ILIsEqual(b->root,id) && !ILIsParent(b->root,id,FALSE))) {
        ILFree(id);
        return NULL;
    }
    return id;
}

static LRESULT CALLBACK browse_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_NCCREATE) {
        WindowStyleLong(hwnd,GWLP_USERDATA,(ULONG_PTR)((CREATESTRUCTW *)lp)->lpCreateParams,TRUE);
        return TRUE;
    }
    struct shell_browse *b=(void *)WindowStyleLong(hwnd,GWLP_USERDATA,0,FALSE);
    if (!b) return 0;
    switch (msg) {
    case BFFM_SETSELECTIONA:
    case BFFM_SETSELECTIONW: {
        WCHAR text[MAX_PATH];
        if (!lp) return FALSE;
        if (!wp) {
            if (!SHGetPathFromIDListW((PCIDLIST_ABSOLUTE)lp,text)) return FALSE;
        } else if (msg==BFFM_SETSELECTIONA) {
            if (!MultiByteToWideChar(CP_ACP,0,(LPCSTR)lp,-1,text,MAX_PATH)) return FALSE;
        } else if (!shell_exec_path((LPCWSTR)lp,text,FALSE)) return FALSE;
        PIDLIST_ABSOLUTE id=browse_folder_id(b,text);
        if (!id) return FALSE;
        ILFree(id);
        shell_strcpy(b->folder,text);
        return TRUE;
    }
    case BFFM_SETOKTEXT:
        if (lp) {
            SIZE_T bytes=((SIZE_T)shell_strlen((LPCWSTR)lp)+1)*sizeof(WCHAR);
            WCHAR *ok=shell_item_task_alloc(bytes);
            if (!ok) return FALSE;
            shell_strcpy(ok,(LPCWSTR)lp);
            if (b->ok) shell_item_task_free(b->ok);
            b->ok=ok;
        }
        return TRUE;
    case BFFM_ENABLEOK:
        b->enabled=!!lp;
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp)!=IDCANCEL) break;
        /* fall through */
    case WM_CLOSE:
    case WM_NCDESTROY:
        b->cancel=TRUE;
        break;
    }
    return 0;
}

PIDLIST_ABSOLUTE WINAPI SHBrowseForFolderW(LPBROWSEINFOW info)
{
    if (!info || (info->ulFlags&(BIF_BROWSEFORCOMPUTER|BIF_BROWSEFORPRINTER)) ||
        !GuiRequest(NULL,GUI_FILE_DIALOG_PICK,EXECUTE_PICK_QUERY,NULL)) return NULL;
    struct shell_browse b={.enabled=TRUE};
    PIDLIST_ABSOLUTE result=NULL,allocated=NULL;
    HWND window=NULL;
    BOOL (WINAPI *destroy)(HWND)=NULL;
    WCHAR root[MAX_PATH]={0},path[MAX_PATH]={0};
    PCIDLIST_ABSOLUTE parent=info->pidlRoot;
    if (parent && IS_INTRESOURCE(parent)) {
        if (FAILED(SHGetFolderLocation(NULL,LOWORD(parent),NULL,0,&allocated))) return NULL;
        parent=allocated;
    }
    if (parent && pidl_word((const BYTE *)parent) &&
        !(shell_pidl_my_computer((const BYTE *)parent) &&
          !pidl_word((const BYTE *)parent+sizeof(shell_computer_item)))) {
        if (!SHGetPathFromIDListW(parent,root)) goto done;
        BOOL directory=FALSE;
        if (FAILED(shell_item_resolve_path(root,b.folder,&directory)) || !directory) goto done;
        b.root=parent;
    }
    if (info->lpfn) {
        /* Keep USER32 demand-loaded for command-line Shell32 clients. */
        HMODULE user=GetModuleHandleW(L"user32.dll");
        if (!user) user=LoadLibraryW(L"user32.dll");
        if (!user) goto done;
        ATOM (WINAPI *reg)(const WNDCLASSW *)=(void *)GetProcAddress(user,"RegisterClassW");
        HWND (WINAPI *create)(DWORD,LPCWSTR,LPCWSTR,DWORD,int,int,int,int,HWND,HMENU,HINSTANCE,void *)=
            (void *)GetProcAddress(user,"CreateWindowExW");
        destroy=(void *)GetProcAddress(user,"DestroyWindow");
        WNDCLASSW wc={.lpfnWndProc=browse_proc,.hInstance=GetModuleHandleW(L"shell32.dll"),
                      .lpszClassName=L"Execute.BrowseForFolder"};
        if (!reg || !create || !destroy || (!reg(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)) goto done;
        window=create(WS_EX_TOOLWINDOW,wc.lpszClassName,info->lpszTitle,WS_POPUP,0,0,0,0,
                      info->hwndOwner,NULL,wc.hInstance,&b);
        if (!window) goto done;
        info->lpfn(window,BFFM_INITIALIZED,0,info->lParam);
        if (b.cancel) goto done;
        if (b.folder[0]) {
            PIDLIST_ABSOLUTE initial=browse_folder_id(&b,b.folder);
            if (initial) {
                info->lpfn(window,BFFM_SELCHANGED,(LPARAM)initial,info->lParam);
                ILFree(initial);
                if (b.cancel) goto done;
            }
        }
    }
    struct execute_folder_picker_exchange request={
        .picker={.options=FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST,
                 .result_capacity=MAX_PATH,.folder=b.folder[0]?b.folder:NULL,.title=info->lpszTitle,
                 .ok_label=b.ok,.result=path},
        .root=root[0]?root:NULL
    };
    if (GuiRequest(info->hwndOwner,GUI_FILE_DIALOG_PICK,EXECUTE_PICK_BROWSE,(unsigned *)&request)) goto done;
    result=browse_folder_id(&b,path);
    if (!result) goto done;
    if (info->lpfn && (!b.folder[0] || !shell_case_equal(b.folder,path)))
        info->lpfn(window,BFFM_SELCHANGED,(LPARAM)result,info->lParam);
    if (!b.enabled || b.cancel) {
        ILFree(result);
        result=NULL;
        goto done;
    }
    if (info->pszDisplayName) {
        SHFILEINFOW file={0};
        SHGetFileInfoW((LPCWSTR)result,0,&file,sizeof(file),SHGFI_PIDL|SHGFI_DISPLAYNAME);
        shell_strcpy(info->pszDisplayName,file.szDisplayName);
    }
    info->iImage=0;
done:
    if (window && shell_is_window(window)) destroy(window);
    if (allocated) ILFree(allocated);
    shell_item_task_free(b.ok);
    return result;
}

#undef SHBrowseForFolder
PIDLIST_ABSOLUTE WINAPI SHBrowseForFolderA(LPBROWSEINFOA info)
{
    if (!info) return NULL;
    WCHAR display[MAX_PATH],*title=shell_acp_string(info->lpszTitle);
    if (info->lpszTitle && !title) return NULL;
    BROWSEINFOW wide={.hwndOwner=info->hwndOwner,.pidlRoot=info->pidlRoot,
        .pszDisplayName=info->pszDisplayName ? display : NULL,.lpszTitle=title,
        .ulFlags=info->ulFlags,.lpfn=info->lpfn,.lParam=info->lParam};
    PIDLIST_ABSOLUTE result=SHBrowseForFolderW(&wide);
    if (result) {
        info->iImage=wide.iImage;
        if (info->pszDisplayName && !WideCharToMultiByte(CP_ACP,0,display,-1,
                                                        info->pszDisplayName,MAX_PATH,NULL,NULL))
            info->pszDisplayName[0]=0;
    }
    shell_item_task_free(title);
    return result;
}
