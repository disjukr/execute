/* A power request lives in the normal Wine handle table. There is no
 * physical power policy or host resource attached to this object. */
/* Count objects with pending requests, independently of how many handles
 * to a given object have been duplicated or how many times it was set. */
static unsigned active_power_objects[4];

struct guest_power_request {
    struct object object;
    DWORD flags,resource,substitutions;
    unsigned counts[ARRAY_SIZE(active_power_objects)];
    WCHAR *reason;
};

static const WCHAR power_request_type_name[]=L"PowerRequest";
static struct type_descr power_request_type={
    {power_request_type_name,sizeof(power_request_type_name)-sizeof(WCHAR)}, STANDARD_RIGHTS_REQUIRED|1,
    {STANDARD_RIGHTS_READ,STANDARD_RIGHTS_WRITE|1,STANDARD_RIGHTS_EXECUTE,STANDARD_RIGHTS_REQUIRED|1}
};

static void destroy_power_request(struct object *object)
{
    struct guest_power_request *request=(struct guest_power_request *)object;
    for (unsigned type=0;type<ARRAY_SIZE(active_power_objects);++type)
        if (request->counts[type]) --active_power_objects[type];
    free(request->reason);
}

static const struct object_ops power_request_ops={
    .size=sizeof(struct guest_power_request),.type=&power_request_type,.destroy=destroy_power_request,
};

EXPORT("createPowerRequest") unsigned create_power_request(unsigned tid,unsigned flags,unsigned resource,
                                                           unsigned substitutions,unsigned chars)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if ((flags!=1 && flags!=2) || (flags==1 && substitutions) || chars<2 ||
        chars>ARRAY_SIZE(guest_mutant_buffer) || !guest_mutant_buffer[0] ||
        guest_mutant_buffer[chars-1]) return STATUS_INVALID_PARAMETER;
    unsigned terminators=0;
    for (unsigned i=0;i<chars;++i) terminators+=!guest_mutant_buffer[i];
    if (!terminators || terminators-1!=substitutions) return STATUS_INVALID_PARAMETER;
    clear_error();
    struct guest_power_request *request=alloc_object(&power_request_ops);
    if (!request) return get_error();
    request->reason=mem_alloc(chars*sizeof(WCHAR));
    if (!request->reason) { release_object(request); return STATUS_NO_MEMORY; }
    memcpy(request->reason,guest_mutant_buffer,chars*sizeof(WCHAR));
    request->flags=flags;
    request->resource=resource;
    request->substitutions=substitutions;
    result[0]=alloc_handle_no_access_check(current->process,request,STANDARD_RIGHTS_REQUIRED|1,0);
    release_object(request);
    return get_error();
}

EXPORT("changePowerRequest") unsigned change_power_request(unsigned tid,unsigned handle,unsigned type,unsigned action)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    if (type>=ARRAY_SIZE(active_power_objects) || (action!=1 && action!=2))
        return STATUS_INVALID_PARAMETER;
    clear_error();
    struct guest_power_request *request=(void *)get_handle_obj(current->process,handle,1,&power_request_ops);
    if (!request) return get_error();
    unsigned *count=request->counts+type;
    unsigned status=STATUS_SUCCESS;
    if (action==1) {
        if (*count==UINT_MAX) status=STATUS_INTEGER_OVERFLOW;
        else if (!(*count)++) ++active_power_objects[type];
    } else if (!*count) status=STATUS_INVALID_PARAMETER;
    else if (!--*count) --active_power_objects[type];
    release_object(request);
    return status;
}
