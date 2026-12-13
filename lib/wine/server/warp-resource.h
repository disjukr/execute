/* Wine owns the NT handles. The opaque backing ID belongs to the WARP
 * resources of a single guest process. */
struct warp_resource {
    struct object object;
    struct list entry;
    uint64_t owner;
    unsigned backing;
};

static struct list warp_resources=LIST_INIT(warp_resources);
static uint64_t next_warp_resource_owner=1;
static const WCHAR warp_resource_name[]=L"DxgkSharedResource";
static struct type_descr warp_resource_type={
    {warp_resource_name,sizeof(warp_resource_name)-sizeof(WCHAR)}, STANDARD_RIGHTS_REQUIRED|3,
    {STANDARD_RIGHTS_READ|2,STANDARD_RIGHTS_WRITE|1,STANDARD_RIGHTS_EXECUTE,STANDARD_RIGHTS_REQUIRED|3}
};

static void destroy_warp_resource(struct object *object)
{
    struct warp_resource *resource=(struct warp_resource *)object;
    list_remove(&resource->entry);
}

static const struct object_ops warp_resource_ops={
    .size=sizeof(struct warp_resource),.type=&warp_resource_type,.destroy=destroy_warp_resource,
};

static unsigned share_warp_resource(struct guest_process *process,unsigned backing,unsigned access)
{
    if (!backing) return STATUS_INVALID_PARAMETER;
    if (!process->warp_resource_owner) {
        /* The object may outlive its process after handle duplication. Its
         * owner identity must survive reuse of both PIDs and process storage. */
        if (!next_warp_resource_owner) return STATUS_INTEGER_OVERFLOW;
        process->warp_resource_owner=next_warp_resource_owner++;
    }
    struct warp_resource *resource=alloc_object(&warp_resource_ops);
    if (!resource) return get_error();
    resource->owner=process->warp_resource_owner;
    resource->backing=backing;
    list_add_tail(&warp_resources,&resource->entry);
    result[0]=alloc_handle_no_access_check(&process->process,resource,access,0);
    release_object(resource);
    return get_error();
}

static unsigned query_warp_resource(struct guest_process *process,obj_handle_t handle)
{
    struct warp_resource *resource=(struct warp_resource *)
        get_handle_obj(&process->process,handle,0,&warp_resource_ops);
    if (!resource) return get_error();
    BOOL owned=resource->owner==process->warp_resource_owner;
    if (owned) result[0]=resource->backing;
    release_object(resource);
    return owned ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
}

static BOOL warp_resource_live(const struct guest_process *process,unsigned backing)
{
    if (!process->warp_resource_owner || !backing) return FALSE;
    const struct warp_resource *resource;
    LIST_FOR_EACH_ENTRY(resource,&warp_resources,struct warp_resource,entry)
        /* A bound composition surface may outlive the last user handle. */
        if (resource->backing==backing && resource->owner==process->warp_resource_owner) return TRUE;
    return FALSE;
}
