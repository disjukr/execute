static NTSTATUS WINAPI guest_format_message_ex(const WCHAR *,ULONG,BOOLEAN,BOOLEAN,BOOLEAN,
                                               va_list *,WCHAR *,ULONG,ULONG *,ULONG);

struct guest_system_message {
    DWORD id;
    const WCHAR *text;
};

static const WCHAR *guest_find_system_message(const struct guest_system_message *messages, SIZE_T count,
                                               DWORD language, DWORD id)
{
    if (language && language!=LANG_USER_DEFAULT && language!=LANG_SYSTEM_DEFAULT &&
        language!=LANGIDFROMLCID(EXECUTE_UI_LANGID) && language!=LANGIDFROMLCID(EXECUTE_DEFAULT_LCID)) {
        SetLastError(ERROR_RESOURCE_LANG_NOT_FOUND);
        return NULL;
    }
    for (SIZE_T i=0; i<count; ++i) if (messages[i].id==id) return messages[i].text;
    SetLastError(ERROR_MR_MID_NOT_FOUND);
    return NULL;
}

/* Resource access is through the compact PE loader, which bounds each mapped
 * resource. Validate block/entry offsets before following Wine's table walk. */
static NTSTATUS guest_find_module_message(HMODULE module,DWORD language,DWORD id,
                                          const MESSAGE_RESOURCE_ENTRY **result)
{
    HRSRC entry = FindResourceExW(module,(LPCWSTR)RT_MESSAGETABLE,MAKEINTRESOURCEW(1),language);
    if (!entry) return GetLastError()==ERROR_RESOURCE_LANG_NOT_FOUND ?
                          STATUS_RESOURCE_LANG_NOT_FOUND : STATUS_RESOURCE_TYPE_NOT_FOUND;
    const MESSAGE_RESOURCE_DATA *resource = LockResource(LoadResource(module,entry));
    SIZE_T size = SizeofResource(module,entry);
    SIZE_T header = FIELD_OFFSET(MESSAGE_RESOURCE_DATA,Blocks);
    if (!resource || size<header ||
        resource->NumberOfBlocks>(size-header)/sizeof(MESSAGE_RESOURCE_BLOCK))
        return STATUS_INVALID_IMAGE_FORMAT;
    for (DWORD i=0; i<resource->NumberOfBlocks; ++i) {
        const MESSAGE_RESOURCE_BLOCK *block = resource->Blocks+i;
        if (id<block->LowId || id>block->HighId) continue;
        SIZE_T offset = block->OffsetToEntries;
        SIZE_T textOffset = FIELD_OFFSET(MESSAGE_RESOURCE_ENTRY,Text);
        for (DWORD remaining=id-block->LowId;; --remaining) {
            if (offset>size || size-offset<textOffset || offset%sizeof(WORD)) break;
            const MESSAGE_RESOURCE_ENTRY *message = (const void *)((const BYTE *)resource+offset);
            if (message->Length<=textOffset || message->Length>size-offset) break;
            if (!remaining) {
                SIZE_T bytes = message->Length-textOffset;
                if (message->Flags&MESSAGE_RESOURCE_UNICODE) {
                    const WCHAR *text = (const WCHAR *)message->Text;
                    for (SIZE_T j=0; j<bytes/sizeof(WCHAR); ++j)
                        if (!text[j]) {
                            *result=message;
                            return STATUS_SUCCESS;
                        }
                } else {
                    for (SIZE_T j=0; j<bytes; ++j)
                        if (!message->Text[j]) {
                            *result=message;
                            return STATUS_SUCCESS;
                        }
                }
                break;
            }
            offset+=message->Length;
        }
        return STATUS_INVALID_IMAGE_FORMAT;
    }
    return STATUS_MESSAGE_NOT_FOUND;
}
