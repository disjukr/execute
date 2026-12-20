/* Private window stations and desktops have separate names and handle
 * lifetimes. They never alias the interactive display or its input queue.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct private_display {
    struct object obj;
    struct object *station; /* NULL for window stations */
    struct private_display *next;
    unsigned chars,bytes;
    WCHAR name[MAX_ATOM_LEN+1];
    unsigned char *descriptor;
};
static struct private_display *private_displays;
static unsigned char display_descriptor[DISPLAY_SECURITY_LIMIT];
EXPORT("displayDescriptor") unsigned char *display_descriptor_buffer(void) { return display_descriptor; }

static void destroy_private_display(struct object *obj)
{
    struct private_display *entry=(struct private_display *)obj;
    struct private_display **p=&private_displays;
    while (*p && *p!=entry) p=&(*p)->next;
    if (*p) *p=entry->next;
    if (entry->station) release_object(entry->station);
    free(entry->descriptor);
}

static const struct object_ops private_display_ops={
    .size=sizeof(struct private_display),.type=&no_type,.close_handle=desktop_close_handle,
    .destroy=destroy_private_display
};
static int mutant_name_equal(const WCHAR *,const WCHAR *,unsigned,int);

static int station_object(const struct object *object)
{
    return object->ops==&winstation_ops ||
           (object->ops==&private_display_ops && !((const struct private_display *)object)->station);
}

#include "display-access.h"

static unsigned create_private_display(unsigned action,unsigned access,unsigned attrs,unsigned chars,unsigned bytes)
{
    struct process *process=current->process;
    struct object *station=NULL;
    if (!chars || chars>MAX_ATOM_LEN || bytes>sizeof(display_descriptor)) return ERROR_INVALID_PARAMETER;
    for (unsigned i=0;i<chars;i++) if (!user_atom_name[i] || user_atom_name[i]=='\\') return ERROR_INVALID_NAME;
    if (action==DISPLAY_CREATE_DESKTOP) {
        station=get_handle_obj(process,process->winstation,WINSTA_CREATEDESKTOP,NULL);
        if (!station) return get_error()==STATUS_ACCESS_DENIED ? ERROR_ACCESS_DENIED : ERROR_INVALID_HANDLE;
        if (!station_object(station)) { release_object(station); return ERROR_INVALID_HANDLE; }
    } else if (chars==7 && mutant_name_equal(user_atom_name,L"WinSta0",7,1)) return ERROR_ACCESS_DENIED;
    const GENERIC_MAPPING *map=station ? &desktop_mapping : &station_mapping;
    access=display_map_access(map,access);
    for (struct private_display *p=private_displays;p;p=p->next)
        if (p->station==station && p->chars==chars && mutant_name_equal(user_atom_name,p->name,chars,1)) {
            if (station) release_object(station);
            if (!station && (attrs&1)) return ERROR_ALREADY_EXISTS; /* CWF_CREATE_ONLY */
            return reopen_display(p,map,access,attrs);
        }
    struct private_display *entry=alloc_object(&private_display_ops);
    if (!entry) {
        if (station) release_object(station);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    entry->station=station;
    entry->next=private_displays;
    private_displays=entry;
    entry->bytes=bytes;
    entry->descriptor=NULL;
    if (bytes) {
        entry->descriptor=mem_alloc(bytes);
        if (!entry->descriptor) { release_object(entry); return ERROR_NOT_ENOUGH_MEMORY; }
        memcpy(entry->descriptor,display_descriptor,bytes);
    }
    entry->chars=chars;
    memcpy(entry->name,user_atom_name,chars*sizeof(WCHAR));
    if (access&MAXIMUM_ALLOWED) access=map->GenericAll;
    result[0]=alloc_handle_no_access_check(process,entry,access,attrs&OBJ_INHERIT);
    release_object(entry);
    return result[0] ? ERROR_SUCCESS : ERROR_NOT_ENOUGH_MEMORY;
}

EXPORT("displayObject") unsigned display_object(unsigned tid,unsigned action,obj_handle_t handle,
                                               unsigned access,unsigned attrs,unsigned chars,unsigned bytes)
{
    current=get_ptid_entry(tid);
    if (!current || current->obj.ops!=&thread_ops) return ERROR_INVALID_PARAMETER;
    clear_error();
    result[0]=0;
    if (action==DISPLAY_CREATE_STATION || action==DISPLAY_CREATE_DESKTOP)
        return create_private_display(action,access,attrs,chars,bytes);
    struct process *process=current->process;
    unsigned required=action==DISPLAY_QUERY_SECURITY ? READ_CONTROL : 0;
    if (action==DISPLAY_SET_SECURITY) {
        if (!attrs || (attrs&~(LABEL_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION)) ||
            bytes<sizeof(SECURITY_DESCRIPTOR_RELATIVE) || bytes>sizeof(display_descriptor))
            return ERROR_INVALID_PARAMETER;
        if (attrs&DACL_SECURITY_INFORMATION) required|=WRITE_DAC;
        if (attrs&LABEL_SECURITY_INFORMATION) required|=WRITE_OWNER;
    }
    struct object *obj=get_handle_obj(process,handle,required,NULL);
    if (!obj) return get_error()==STATUS_ACCESS_DENIED ? ERROR_ACCESS_DENIED : ERROR_INVALID_HANDLE;
    struct private_display *entry=obj->ops==&private_display_ops ? (struct private_display *)obj : NULL;
    unsigned error=ERROR_INVALID_HANDLE;
    if (entry || obj->ops==&winstation_ops || obj->ops==&desktop_ops) {
        int station=station_object(obj);
        if (action==DISPLAY_SET_STATION && station) {
            process->winstation=handle;
            error=ERROR_SUCCESS;
        } else if ((action==DISPLAY_CLOSE_STATION && station) || (action==DISPLAY_CLOSE_DESKTOP && !station)) {
            error=close_handle(process,handle) ? ERROR_BUSY : ERROR_SUCCESS;
        } else if (entry && action==DISPLAY_QUERY_NAME) {
            result[0]=entry->chars;
            memcpy(user_atom_name,entry->name,entry->chars*sizeof(WCHAR));
            error=ERROR_SUCCESS;
        } else if (entry && action==DISPLAY_QUERY_SECURITY) {
            if (entry->bytes) memcpy(display_descriptor,entry->descriptor,entry->bytes);
            result[0]=entry->bytes;
            error=ERROR_SUCCESS;
        } else if (entry && action==DISPLAY_SET_SECURITY) {
            unsigned char *copy=mem_alloc(bytes);
            if (!copy) error=ERROR_NOT_ENOUGH_MEMORY;
            else {
                memcpy(copy,display_descriptor,bytes);
                free(entry->descriptor);
                entry->descriptor=copy;
                entry->bytes=bytes;
                error=ERROR_SUCCESS;
            }
        }
    }
    release_object(obj);
    return error;
}
