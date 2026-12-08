/* Wine shell32/shellord.c records a document in the shell MRU or clears that
 * list for a null argument. In Execute the list is per guest desktop: do not
 * write through host-backed registry or guest filesystem adapters. */
void WINAPI SHAddToRecentDocs(UINT flags, LPCVOID document)
{
    if (!document) {
        GuiRequest(NULL,GUI_SHELL_RECENT,0,NULL);
        return;
    }
    WCHAR converted[MAX_PATH], path[MAX_PATH];
    LPCWSTR raw=NULL;
    LPCWSTR app_id=NULL;
    PWSTR owned=NULL;
    switch (flags) {
    case SHARD_PATHW:
        raw=document;
        break;
    case SHARD_PATHA: {
        LPCSTR ansi=document;
        UINT length=0;
        while (length<MAX_PATH && ansi[length]) ++length;
        if (length>=MAX_PATH ||
                !MultiByteToWideChar(CP_ACP,0,ansi,length+1,converted,MAX_PATH)) return;
        raw=converted;
        break;
    }
    case SHARD_APPIDINFOIDLIST: {
        const SHARDAPPIDINFOIDLIST *info=document;
        if (!info->pszAppID || !*info->pszAppID) return;
        app_id=info->pszAppID;
        document=info->pidl;
        /* Fall through to the same filesystem PIDL decoder. */
    }
    case SHARD_PIDL:
        if (!shell_pidl_path(document,converted,NULL)) return;
        raw=converted;
        break;
    case SHARD_APPIDINFO: {
        const SHARDAPPIDINFO *info=document;
        if (!info->pszAppID || !*info->pszAppID || !info->psi) return;
        app_id=info->pszAppID;
        if (FAILED(info->psi->lpVtbl->GetDisplayName(info->psi,SIGDN_FILESYSPATH,&owned))) return;
        raw=owned;
        break;
    }
    case SHARD_SHELLITEM: {
        IShellItem *item=(IShellItem *)document;
        if (FAILED(item->lpVtbl->GetDisplayName(item,SIGDN_FILESYSPATH,&owned))) return;
        raw=owned;
        break;
    }
    default:
        return; /* Shortcuts and virtual shell objects are not guest documents. */
    }
    if (shell_exec_path(raw,path,FALSE)) {
        UINT length=shell_path_length(path);
        UINT app_length=0;
        while (app_id && app_length<129 && app_id[app_length]) ++app_length;
        if (length>3 && path[length-1]!=L'\\' && app_length<129) {
            const WCHAR *entry[2]={path,app_id};
            GuiRequest(NULL,GUI_SHELL_RECENT,1,(unsigned *)entry);
        }
    }
    shell_item_task_free(owned);
}
