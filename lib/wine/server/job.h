/* Worker transport for Wine jobs. The payload uses the AMD64 layout, even
 * though the process server is wasm32. No host processes are in these jobs. */
static struct guest_process *job_exits;
static void terminate_job_process(struct process *process,int code)
{
    if (process->is_terminating) return;
    struct guest_process *guest=(struct guest_process *)grab_object(process);
    guest->job_exit_code=code;
    guest->next_job_exit=job_exits;
    job_exits=guest;
    terminate_process(process,NULL,code);
}

/* Do not enter JS while Wine walks its process and child job lists. Keep
 * the process ID alive until the broker can dispose of its workers. */
EXPORT("takeJobExit") uint64_t take_job_exit(void)
{
    struct guest_process *guest=job_exits;
    if (!guest) return 0;
    uint64_t record=((uint64_t)guest->job_exit_code<<32)|guest->process.id;
    job_exits=guest->next_job_exit;
    release_object(guest);
    return record;
}

EXPORT("jobObject") unsigned job_object(unsigned tid,unsigned open,unsigned root,unsigned access,
                                       unsigned flags,unsigned chars)
{
    return open ? open_guest_sync(tid,root,access,flags,chars,&job_ops) :
                  create_guest_sync(tid,root,access,flags,0,0,chars,&job_ops);
}

static union {
    uint64_t u64[4097];
    uint32_t u32[8194];
} job_info;
EXPORT("jobBuffer") void *job_buffer(void) { return &job_info; }

static unsigned query_guest_job(struct job *job,unsigned kind,unsigned size)
{
    unsigned required;
    switch (kind)
    {
    case JobObjectBasicAccountingInformation: required=48; break;
    case JobObjectBasicLimitInformation: required=64; break;
    case JobObjectBasicProcessIdList: required=8; break;
    case JobObjectBasicUIRestrictions: required=4; break;
    case JobObjectBasicAndIoAccountingInformation: required=96; break;
    case JobObjectExtendedLimitInformation: required=144; break;
    default: return STATUS_INVALID_INFO_CLASS;
    }
    result[0]=required;
    if (size<required) return STATUS_INFO_LENGTH_MISMATCH;
    memset(&job_info,0,required);
    switch (kind)
    {
    case JobObjectBasicAccountingInformation:
    case JobObjectBasicAndIoAccountingInformation:
        job_info.u32[9]=job->total_processes;
        job_info.u32[10]=job->num_processes;
        break;
    case JobObjectBasicLimitInformation:
    case JobObjectExtendedLimitInformation:
        job_info.u32[4]=job->limit_flags;
        job_info.u32[10]=job->active_limit;
        if (kind==JobObjectExtendedLimitInformation) job_info.u64[14]=job->process_memory_limit;
        break;
    case JobObjectBasicProcessIdList: {
        unsigned count=min((size-8)/8,4096u);
        process_id_t *ids=job_info.u32+2;
        unsigned used=get_job_pids(job,ids,ids+count)-ids;
        for (unsigned i=used;i>0;--i) job_info.u64[i]=ids[i-1];
        job_info.u32[0]=job->num_processes;
        job_info.u32[1]=used;
        result[0]=8+8*used;
        if (used<job->num_processes) return STATUS_MORE_ENTRIES;
        break;
    }
    case JobObjectBasicUIRestrictions: job_info.u32[0]=job->ui_limits; break;
    }
    return STATUS_SUCCESS;
}

static unsigned set_guest_job(struct job *job,unsigned kind,unsigned size)
{
    switch (kind)
    {
    case JobObjectBasicUIRestrictions:
        if (size!=4) return STATUS_INFO_LENGTH_MISMATCH;
        if (job_info.u32[0]&~0xffu) return STATUS_INVALID_PARAMETER;
        job->ui_limits=job_info.u32[0];
        return STATUS_SUCCESS;
    case JobObjectBasicLimitInformation:
    case JobObjectExtendedLimitInformation: {
        if (size!=(kind==JobObjectBasicLimitInformation ? 64 : 144)) return STATUS_INFO_LENGTH_MISMATCH;
        unsigned flags=job_info.u32[4];
        unsigned supported=JOB_OBJECT_LIMIT_ACTIVE_PROCESS|JOB_OBJECT_LIMIT_BREAKAWAY_OK|
            JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK|JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        if (kind==JobObjectExtendedLimitInformation)
            supported|=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        if (flags&~supported) return STATUS_NOT_SUPPORTED;
        if ((flags&JOB_OBJECT_LIMIT_PROCESS_MEMORY) && !job_info.u64[14]) return STATUS_INVALID_PARAMETER;
        job->limit_flags=flags;
        job->active_limit=(flags&JOB_OBJECT_LIMIT_ACTIVE_PROCESS) ? job_info.u32[10] : 0;
        job->process_memory_limit=(flags&JOB_OBJECT_LIMIT_PROCESS_MEMORY) ? job_info.u64[14] : 0;
        return STATUS_SUCCESS;
    }
    default: return STATUS_INVALID_INFO_CLASS;
    }
}

static int job_full(struct job *job,struct process *process)
{
    for (;job;job=job->parent)
        /* An explicit zero limit closes admission without terminating the
         * existing members. It is distinct from clearing the limit flag. */
        if ((job->limit_flags&JOB_OBJECT_LIMIT_ACTIVE_PROCESS) &&
            job->num_processes>=job->active_limit && (!process || !process_in_job(job,process)))
        {
            add_job_completion(job,JOB_OBJECT_MSG_ACTIVE_PROCESS_LIMIT,0);
            return 1;
        }
    return 0;
}

EXPORT("jobAction") unsigned job_action(unsigned tid,unsigned op,unsigned handle,unsigned arg,unsigned size)
{
    current=get_ptid_entry(tid);
    if (!current) return STATUS_INVALID_CID;
    clear_error();
    result[0]=0;
    switch (op)
    {
    case 1:
        req_process_in_job(&(struct process_in_job_request){.job=handle,.process=arg},NULL);
        break;
    case 2: {
        struct job *job=get_job_obj(current->process,handle,JOB_OBJECT_ASSIGN_PROCESS);
        if (!job) return get_error();
        struct process *process=get_process_from_handle(arg,PROCESS_SET_QUOTA|PROCESS_TERMINATE);
        int full=process && job_full(job,process);
        if (process) release_object(process);
        release_object(job);
        if (!process) return get_error();
        if (full) return STATUS_QUOTA_EXCEEDED;
        req_assign_job(&(struct assign_job_request){.job=handle,.process=arg},NULL);
        break;
    }
    case 3:
        req_terminate_job(&(struct terminate_job_request){.handle=handle,.status=arg},NULL);
        break;
    case 4:
    case 5: {
        if (op==5 && arg==JobObjectAssociateCompletionPortInformation)
        {
            if (size!=16) return STATUS_INFO_LENGTH_MISMATCH;
            req_set_job_completion_port(&(struct set_job_completion_port_request){
                .job=handle,.port=job_info.u32[2],.key=job_info.u64[0]},NULL);
            break;
        }
        struct job *job;
        if (!handle && op==4)
        {
            if (!current->process->job) return STATUS_ACCESS_DENIED;
            job=(struct job *)grab_object(current->process->job);
        }
        else job=get_job_obj(current->process,handle,op==4 ? JOB_OBJECT_QUERY : JOB_OBJECT_SET_ATTRIBUTES);
        if (!job) return get_error();
        unsigned status=op==4 ? query_guest_job(job,arg,size) : set_guest_job(job,arg,size);
        release_object(job);
        return status;
    }
    default: return STATUS_INVALID_PARAMETER;
    }
    return get_error();
}
