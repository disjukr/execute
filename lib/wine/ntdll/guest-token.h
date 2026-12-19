/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Handles share Wine's local guest identity. Encoded level zero denotes a
 * primary token, and the impersonation levels start at one. */
/* The local account has one privilege, SeChangeNotifyPrivilege. Updating an
 * access token cannot introduce a privilege or a SID into this account. */
#define TOKEN_RESTRICT_LIMIT 20
struct guest_sid { SID sid; DWORD tail[SID_MAX_SUB_AUTHORITIES-1]; };
struct guest_token_data {
    LUID id,modified;
    unsigned object_label[2];
    unsigned integrity,mandatory,deny_only,filtered,privilege,restricted_count;
    struct guest_sid restricted[TOKEN_RESTRICT_LIMIT];
    unsigned dacl_bytes;
    _Alignas(4) BYTE dacl[2048];
};
struct guest_token_state { unsigned refs; struct guest_token_data data; };
_Static_assert(sizeof(struct guest_token_state)<=PAGE,"guest token object");
static struct guest_token_state guest_primary={
    .refs=1,.data={.integrity=SECURITY_MANDATORY_MEDIUM_RID,.mandatory=TOKEN_MANDATORY_POLICY_NO_WRITEUP,
                   .object_label={SECURITY_MANDATORY_MEDIUM_RID,SYSTEM_MANDATORY_LABEL_NO_WRITE_UP},
                   .privilege=SE_PRIVILEGE_ENABLED|SE_PRIVILEGE_ENABLED_BY_DEFAULT}
};
static const struct guest_sid guest_account_sids[]={
    {{SID_REVISION,5,SECURITY_NT_AUTHORITY,{SECURITY_NT_NON_UNIQUE}},{0,0,0,1000}},
    {{SID_REVISION,1,SECURITY_WORLD_SID_AUTHORITY,{SECURITY_WORLD_RID}}},
    {{SID_REVISION,1,SECURITY_NT_AUTHORITY,{SECURITY_INTERACTIVE_RID}}},
    {{SID_REVISION,2,SECURITY_NT_AUTHORITY,{SECURITY_BUILTIN_DOMAIN_RID}},{DOMAIN_ALIAS_RID_USERS}},
    {{SID_REVISION,3,SECURITY_NT_AUTHORITY,{SECURITY_LOGON_IDS_RID}},{0,1}}
};
extern unsigned worker_tid(void);
static unsigned next_token_luid;

/* Values are unique within the broker. Handle duplication preserves them,
 * while a filtered or duplicated token gets its own identity. */
static LUID new_token_luid(void)
{
    return (LUID){++next_token_luid,worker_tid()};
}

static void release_guest_token(struct guest_token_state *state)
{
    if (state && !--state->refs) vm_release_frames(state,PAGE);
}

struct guest_query_token {
    struct guest_query_token *next;
    uint64_t handle;
    unsigned access;
    unsigned level;
    struct guest_token_state *state;
};
static struct guest_query_token *guest_query_tokens;
static uint64_t token_serial;

static const struct guest_query_token *find_guest_token(uint64_t handle)
{
    const struct guest_query_token *token=guest_query_tokens;
    while (token && token->handle!=handle) token=token->next;
    return token;
}

static NTSTATUS open_token_locked(unsigned access,unsigned available,uintptr_t output,unsigned level,
                                  struct guest_token_state *state)
{
    /* MAXIMUM_ALLOWED selects the available rights on this guest object.
     * Explicit requests for additional rights must still fail. */
    if (access & ~(MAXIMUM_ALLOWED|available)) return STATUS_ACCESS_DENIED;
    if (access & MAXIMUM_ALLOWED) access=available;
    if (!guest_can_access(output,8,WRITE)) return STATUS_ACCESS_VIOLATION;
    struct guest_query_token *token=token_serial<GUEST_TOKEN_MASK ? vm_frames(PAGE) : NULL;
    if (!token) return STATUS_NO_MEMORY;
    uint64_t handle=GUEST_TOKEN_TAG|++token_serial;
    ++state->refs;
    if (!state->data.id.LowPart) state->data.id=state->data.modified=new_token_luid();
    *token=(struct guest_query_token){guest_query_tokens,handle,access,level,state};
    guest_query_tokens=token;
    guest_write(output,&handle,8);
    return STATUS_SUCCESS;
}

uint32_t open_guest_query_token(uint64_t process, unsigned access, uintptr_t output)
{
    if (process!=UINT64_MAX) return STATUS_INVALID_HANDLE;
    begin_mapping();
    const NTSTATUS status=open_token_locked(access,TOKEN_ALL_ACCESS,output,0,&guest_primary);
    end_mapping();
    return status;
}

uint32_t duplicate_guest_token_handle(uint64_t handle,uintptr_t output,unsigned access,
                                     unsigned attributes,unsigned options)
{
    if (attributes) return STATUS_NOT_SUPPORTED;
    begin_mapping();
    const struct guest_query_token *token=find_guest_token(handle);
    NTSTATUS status=STATUS_INVALID_HANDLE;
    if (token) {
        if (options&DUPLICATE_SAME_ACCESS) access=token->access;
        status=open_token_locked(access,token->access,output,token->level,token->state);
        if (options&DUPLICATE_CLOSE_SOURCE) close_guest_query_token(handle);
    }
    end_mapping();
    return status;
}

uint32_t open_guest_thread_token(uint64_t thread, unsigned access, uintptr_t output, unsigned level)
{
    if (thread!=UINT64_MAX-1) return STATUS_INVALID_HANDLE;
    if (!level) return STATUS_NO_TOKEN;
    if (level==SecurityAnonymous+1) return STATUS_CANT_OPEN_ANONYMOUS;
    begin_mapping();
    const unsigned available=level==SecurityIdentification+1 ? TOKEN_QUERY : TOKEN_ALL_ACCESS;
    struct guest_token_state *state=*thread_token_address();
    const NTSTATUS status=open_token_locked(access,available,output,level,state ? state : &guest_primary);
    end_mapping();
    return status;
}

uint32_t open_initial_thread_token(unsigned access,uintptr_t output,unsigned level,const void *data)
{
    if (level<SecurityIdentification+1 || level>SecurityImpersonation+1) return STATUS_BAD_IMPERSONATION_LEVEL;
    begin_mapping();
    struct guest_token_state *copy=vm_frames(PAGE);
    NTSTATUS status=STATUS_NO_MEMORY;
    if (copy) {
        copy->refs=1;
        __builtin_memcpy(&copy->data,data,sizeof(copy->data));
        /* Opening a suspended thread for inspection does not grant the
         * caller a way to modify its initial impersonation token. */
        status=open_token_locked(access,TOKEN_QUERY,output,level,copy);
        release_guest_token(copy);
    }
    end_mapping();
    return status;
}

uint32_t duplicate_guest_token(uint64_t handle, unsigned access, uintptr_t attributes,
                               unsigned type, uintptr_t output)
{
    if (type!=TokenPrimary && type!=TokenImpersonation) return STATUS_INVALID_PARAMETER;
    begin_mapping();
    NTSTATUS status;
    const struct guest_query_token *source=find_guest_token(handle);
    if (!source) { status=STATUS_INVALID_HANDLE; goto done; }
    if (!(source->access&TOKEN_DUPLICATE)) { status=STATUS_ACCESS_DENIED; goto done; }
    unsigned level=source->level ? source->level-1 : SecurityImpersonation;
    if (attributes) {
        OBJECT_ATTRIBUTES attr;
        status=STATUS_ACCESS_VIOLATION;
        if (!guest_can_access(attributes,sizeof(attr),READ)) goto done;
        guest_read(&attr,attributes,sizeof(attr));
        status=STATUS_INVALID_PARAMETER;
        if (attr.Length!=sizeof(attr) || attr.RootDirectory || attr.ObjectName ||
            attr.Attributes || attr.SecurityDescriptor) goto done;
        if (attr.SecurityQualityOfService) {
            SECURITY_QUALITY_OF_SERVICE qos;
            const uintptr_t address=(uintptr_t)attr.SecurityQualityOfService;
            status=STATUS_ACCESS_VIOLATION;
            if (!guest_can_access(address,sizeof(qos),READ)) goto done;
            guest_read(&qos,address,sizeof(qos));
            status=STATUS_INVALID_PARAMETER;
            if (qos.Length!=sizeof(qos) || qos.ContextTrackingMode>SECURITY_DYNAMIC_TRACKING) goto done;
            level=qos.ImpersonationLevel;
        }
    }
    status=STATUS_BAD_IMPERSONATION_LEVEL;
    if (level<SecurityIdentification || level>SecurityImpersonation || (source->level && (level>=source->level ||
        (type==TokenPrimary && source->level<=SecurityIdentification+1)))) goto done;
    struct guest_token_state *copy=vm_frames(PAGE);
    if (!copy) { status=STATUS_NO_MEMORY; goto done; }
    copy->refs=1;
    copy->data=source->state->data;
    copy->data.id=copy->data.modified=new_token_luid();
    status=open_token_locked(access ? access : source->access,TOKEN_ALL_ACCESS,output,
                             type==TokenPrimary ? 0 : level+1,copy);
    release_guest_token(copy);
done:
    end_mapping();
    return status;
}

uint32_t guest_impersonation_data(uint64_t handle,unsigned *level,const void **data)
{
    *data=NULL;
    *level=0;
    if (!handle) return STATUS_SUCCESS;
    const struct guest_query_token *token=find_guest_token(handle);
    if (!token) return STATUS_INVALID_HANDLE;
    if (!(token->access&TOKEN_IMPERSONATE)) return STATUS_ACCESS_DENIED;
    if (!token->level) return STATUS_BAD_TOKEN_TYPE;
    *level=token->level;
    *data=&token->state->data;
    return STATUS_SUCCESS;
}

uintptr_t allocate_thread_token(unsigned level,unsigned *active_level)
{
    if (!level || level>SecurityImpersonation+1 || *thread_token_address()) return 0;
    begin_mapping();
    struct guest_token_state *copy=vm_frames(PAGE);
    if (copy) {
        copy->refs=1;
        *thread_token_address()=copy;
        *active_level=level;
    }
    end_mapping();
    return copy ? (uintptr_t)&copy->data : 0;
}

uint32_t assign_guest_thread_token(uint64_t handle, unsigned *level)
{
    begin_mapping();
    struct guest_token_state **slot=thread_token_address();
    if (!handle) {
        release_guest_token(*slot);
        *slot=NULL;
        *level=0;
        end_mapping();
        return STATUS_SUCCESS;
    }
    const struct guest_query_token *source=find_guest_token(handle);
    NTSTATUS status=STATUS_INVALID_HANDLE;
    if (source) {
        if (!(source->access&TOKEN_IMPERSONATE)) status=STATUS_ACCESS_DENIED;
        else if (!source->level) status=STATUS_BAD_TOKEN_TYPE;
        else {
            ++source->state->refs;
            release_guest_token(*slot);
            *slot=source->state;
            *level=source->level;
            status=STATUS_SUCCESS;
        }
    }
    end_mapping();
    return status;
}

static unsigned guest_sid_size(const struct guest_sid *sid)
{
    return 8+4*sid->sid.SubAuthorityCount;
}

static BOOL same_guest_sid(const struct guest_sid *a,const struct guest_sid *b)
{
    unsigned n=guest_sid_size(a);
    if (guest_sid_size(b)!=n) return FALSE;
    for (unsigned i=0;i<n;i++) if (((const BYTE *)a)[i]!=((const BYTE *)b)[i]) return FALSE;
    return TRUE;
}

static NTSTATUS read_token_sid(uintptr_t address,struct guest_sid *sid)
{
    if (!guest_can_access(address,8,READ)) return STATUS_ACCESS_VIOLATION;
    *sid=(struct guest_sid){0};
    guest_read(sid,address,8);
    if (sid->sid.Revision!=SID_REVISION || sid->sid.SubAuthorityCount>SID_MAX_SUB_AUTHORITIES)
        return STATUS_INVALID_SID;
    if (!guest_can_access(address,guest_sid_size(sid),READ)) return STATUS_ACCESS_VIOLATION;
    guest_read(sid,address,guest_sid_size(sid));
    return STATUS_SUCCESS;
}

static NTSTATUS filter_token_sids(struct guest_token_data *data,const struct guest_token_data *original,
                                  uintptr_t list,BOOL restricting)
{
    if (!list) return STATUS_SUCCESS;
    DWORD count;
    if (!guest_can_access(list,sizeof(count),READ)) return STATUS_ACCESS_VIOLATION;
    guest_read(&count,list,sizeof(count));
    if (!count) return STATUS_SUCCESS;
    if (count>256) return STATUS_INVALID_PARAMETER;
    uintptr_t groups=list+offsetof(TOKEN_GROUPS,Groups);
    if (!guest_can_access(groups,count*sizeof(SID_AND_ATTRIBUTES),READ)) return STATUS_ACCESS_VIOLATION;
    if (restricting) data->restricted_count=0;
    for (unsigned i=0;i<count;i++) {
        SID_AND_ATTRIBUTES entry;
        struct guest_sid sid;
        guest_read(&entry,groups+i*sizeof(entry),sizeof(entry));
        NTSTATUS status=read_token_sid((uintptr_t)entry.Sid,&sid);
        if (status) return status;
        if (!restricting) {
            for (unsigned j=0;j<ARRAY_SIZE(guest_account_sids);j++)
                if (same_guest_sid(&sid,&guest_account_sids[j])) data->deny_only|=1u<<j;
            continue;
        }
        if (entry.Attributes) return STATUS_INVALID_PARAMETER;
        if (original->restricted_count) {
            unsigned j=0;
            while (j<original->restricted_count && !same_guest_sid(&sid,&original->restricted[j])) ++j;
            if (j==original->restricted_count) continue;
        }
        if (data->restricted_count==TOKEN_RESTRICT_LIMIT) return STATUS_NOT_SUPPORTED;
        data->restricted[data->restricted_count++]=sid;
    }
    /* An empty intersection must never become an unrestricted token. */
    if (restricting && !data->restricted_count) return STATUS_ACCESS_DENIED;
    return STATUS_SUCCESS;
}

/* A filtered token is an independent object. SeChangeNotifyPrivilege is
 * retained by DISABLE_MAX_PRIVILEGE, but may be explicitly deleted. */
uint32_t filter_guest_token(uint64_t handle,unsigned flags,uintptr_t disabled,uintptr_t deleted,
                            uintptr_t restricted,uintptr_t output)
{
    if (flags&~(DISABLE_MAX_PRIVILEGE|LUA_TOKEN)) return STATUS_NOT_SUPPORTED;
    begin_mapping();
    NTSTATUS status=STATUS_INVALID_HANDLE;
    const struct guest_query_token *source=find_guest_token(handle);
    if (!source) goto done;
    status=STATUS_ACCESS_DENIED;
    if (!(source->access&TOKEN_DUPLICATE)) goto done;
    struct guest_token_state *copy=vm_frames(PAGE);
    if (!copy) { status=STATUS_NO_MEMORY; goto done; }
    copy->refs=1;
    copy->data=source->state->data;
    copy->data.id=copy->data.modified=new_token_luid();
    copy->data.filtered=1;
    status=filter_token_sids(&copy->data,&source->state->data,disabled,FALSE);
    if (!status) status=filter_token_sids(&copy->data,&source->state->data,restricted,TRUE);
    if (!status && deleted && !(flags&DISABLE_MAX_PRIVILEGE)) {
        DWORD count;
        if (!guest_can_access(deleted,4,READ)) status=STATUS_ACCESS_VIOLATION;
        else {
            guest_read(&count,deleted,4);
            uintptr_t values=deleted+offsetof(TOKEN_PRIVILEGES,Privileges);
            if (count>256) status=STATUS_INVALID_PARAMETER;
            else if (count && !guest_can_access(values,count*sizeof(LUID_AND_ATTRIBUTES),READ))
                status=STATUS_ACCESS_VIOLATION;
            else for (unsigned i=0;i<count;i++) {
                LUID_AND_ATTRIBUTES item;
                guest_read(&item,values+i*sizeof(item),sizeof(item));
                if (item.Luid.LowPart==23 && !item.Luid.HighPart) copy->data.privilege=SE_PRIVILEGE_REMOVED;
            }
        }
    }
    if (!status) status=open_token_locked(source->access,TOKEN_ALL_ACCESS,output,source->level,copy);
    release_guest_token(copy);
done:
    end_mapping();
    return status;
}

static NTSTATUS guest_token_copy(uintptr_t output, unsigned capacity, uintptr_t returned,
                                const void *data, ULONG needed)
{
    if (returned && !guest_can_access(returned,4,WRITE)) return STATUS_ACCESS_VIOLATION;
    if (capacity>=needed && !guest_can_access(output,needed,WRITE)) return STATUS_ACCESS_VIOLATION;
    if (returned) guest_write(returned,&needed,4);
    if (capacity<needed) return STATUS_BUFFER_TOO_SMALL;
    guest_write(output,data,needed);
    return STATUS_SUCCESS;
}

uint32_t adjust_guest_privileges(uint64_t handle,unsigned disable,uintptr_t input,unsigned size,
                                 uintptr_t previous,uintptr_t returned)
{
    begin_mapping();
    const struct guest_query_token *token=find_guest_token(handle);
    NTSTATUS status=STATUS_INVALID_HANDLE;
    if (!token) goto done;
    status=STATUS_ACCESS_DENIED;
    if (!(token->access&TOKEN_ADJUST_PRIVILEGES) || (previous && !(token->access&TOKEN_QUERY))) goto done;
    struct guest_token_data *data=&token->state->data;
    const unsigned before=data->privilege;
    unsigned after=before;
    BOOL missing=FALSE;
    if (disable) after&=~SE_PRIVILEGE_ENABLED;
    else {
        DWORD count;
        status=STATUS_ACCESS_VIOLATION;
        if (!guest_can_access(input,4,READ)) goto done;
        guest_read(&count,input,4);
        if (count>256) { status=STATUS_INVALID_PARAMETER; goto done; }
        uintptr_t entries=input+offsetof(TOKEN_PRIVILEGES,Privileges);
        if (count && !guest_can_access(entries,count*sizeof(LUID_AND_ATTRIBUTES),READ)) goto done;
        for (unsigned i=0;i<count;i++) {
            LUID_AND_ATTRIBUTES item;
            guest_read(&item,entries+i*sizeof(item),sizeof(item));
            if (item.Luid.LowPart!=23 || item.Luid.HighPart || (after&SE_PRIVILEGE_REMOVED))
                missing=TRUE;
            else if (item.Attributes&SE_PRIVILEGE_REMOVED) after=SE_PRIVILEGE_REMOVED;
            else after=(before&~SE_PRIVILEGE_ENABLED)|(item.Attributes&SE_PRIVILEGE_ENABLED);
        }
    }
    if (previous) {
        TOKEN_PRIVILEGES result={before!=after && !(after&SE_PRIVILEGE_REMOVED),{{{23,0},before}}};
        status=guest_token_copy(previous,size,returned,&result,result.PrivilegeCount ? sizeof(result) : 4);
        if (status) goto done;
    }
    if (after!=before) data->modified=new_token_luid();
    data->privilege=after;
    status=missing ? STATUS_NOT_ALL_ASSIGNED : STATUS_SUCCESS;
done:
    end_mapping();
    return status;
}

static NTSTATUS set_token_dacl(struct guest_token_data *data,uintptr_t address)
{
    ACL acl;
    if (!address) { data->dacl_bytes=0; return STATUS_SUCCESS; }
    if (!guest_can_access(address,sizeof(acl),READ)) return STATUS_ACCESS_VIOLATION;
    guest_read(&acl,address,sizeof(acl));
    if (acl.AclSize<sizeof(acl) || acl.AclSize%4 ||
        (acl.AclRevision!=ACL_REVISION && acl.AclRevision!=4)) return STATUS_INVALID_ACL;
    if (acl.AclSize>sizeof(data->dacl)) return STATUS_NOT_SUPPORTED;
    if (!guest_can_access(address,acl.AclSize,READ)) return STATUS_ACCESS_VIOLATION;
    unsigned offset=sizeof(acl);
    for (unsigned i=0;i<acl.AceCount;i++) {
        ACE_HEADER ace;
        if (acl.AclSize-offset<sizeof(ace)) return STATUS_INVALID_ACL;
        guest_read(&ace,address+offset,sizeof(ace));
        if (ace.AceSize%4 || ace.AceSize<16 || ace.AceSize>acl.AclSize-offset) return STATUS_INVALID_ACL;
        if (ace.AceType!=ACCESS_ALLOWED_ACE_TYPE && ace.AceType!=ACCESS_DENIED_ACE_TYPE)
            return STATUS_NOT_SUPPORTED;
        struct guest_sid sid;
        if (read_token_sid(address+offset+8,&sid) || 8+guest_sid_size(&sid)!=ace.AceSize)
            return STATUS_INVALID_ACL;
        offset+=ace.AceSize;
    }
    data->dacl_bytes=acl.AclSize;
    guest_read(data->dacl,address,acl.AclSize);
    return STATUS_SUCCESS;
}

/* The mandatory label on the token object controls access to the object,
 * separately from the integrity level of the identity it represents. */
uint32_t guest_token_label(uint64_t handle,unsigned write,uintptr_t values)
{
    begin_mapping();
    NTSTATUS status=STATUS_INVALID_HANDLE;
    const struct guest_query_token *token=find_guest_token(handle);
    if (!token) goto done;
    status=STATUS_ACCESS_DENIED;
    if (!(token->access&(write ? WRITE_OWNER : READ_CONTROL))) goto done;
    unsigned label[2];
    if (!guest_can_access(values,sizeof(label),write ? READ : WRITE)) {
        status=STATUS_ACCESS_VIOLATION;
        goto done;
    }
    if (write) {
        guest_read(label,values,sizeof(label));
        if (label[0]>guest_primary.data.integrity) goto done;
        if (label[1]&~SYSTEM_MANDATORY_LABEL_VALID_MASK) { status=STATUS_INVALID_PARAMETER; goto done; }
        __builtin_memcpy(token->state->data.object_label,label,sizeof(label));
    } else guest_write(values,token->state->data.object_label,sizeof(label));
    status=STATUS_SUCCESS;
done:
    end_mapping();
    return status;
}

uint32_t set_guest_token(uint64_t handle,unsigned kind,uintptr_t input,unsigned length)
{
    begin_mapping();
    NTSTATUS status=STATUS_INVALID_HANDLE;
    const struct guest_query_token *token=find_guest_token(handle);
    if (!token) goto done;
    status=STATUS_ACCESS_DENIED;
    if (!(token->access&TOKEN_ADJUST_DEFAULT)) goto done;
    struct guest_token_data *data=&token->state->data;
    unsigned need=kind==TokenIntegrityLevel ? sizeof(TOKEN_MANDATORY_LABEL) :
                  kind==TokenDefaultDacl ? sizeof(TOKEN_DEFAULT_DACL) :
                  kind==TokenMandatoryPolicy ? sizeof(DWORD) : 0;
    if (!need) { status=STATUS_NOT_SUPPORTED; goto done; }
    if (length<need) { status=STATUS_INFO_LENGTH_MISMATCH; goto done; }
    if (!guest_can_access(input,need,READ)) { status=STATUS_ACCESS_VIOLATION; goto done; }
    if (kind==TokenDefaultDacl) {
        TOKEN_DEFAULT_DACL info;
        guest_read(&info,input,sizeof(info));
        status=set_token_dacl(data,(uintptr_t)info.DefaultDacl);
    } else if (kind==TokenMandatoryPolicy) {
        DWORD policy;
        guest_read(&policy,input,4);
        if (policy&~TOKEN_MANDATORY_POLICY_VALID_MASK) status=STATUS_INVALID_PARAMETER;
        else if ((policy&data->mandatory)==data->mandatory) { data->mandatory=policy; status=STATUS_SUCCESS; }
    } else {
        TOKEN_MANDATORY_LABEL label;
        struct guest_sid sid;
        guest_read(&label,input,sizeof(label));
        status=read_token_sid((uintptr_t)label.Label.Sid,&sid);
        if (status) goto done;
        struct guest_sid mandatory={{SID_REVISION,1,SECURITY_MANDATORY_LABEL_AUTHORITY,{sid.sid.SubAuthority[0]}}};
        if (!same_guest_sid(&sid,&mandatory)) status=STATUS_INVALID_SID;
        else if (sid.sid.SubAuthority[0]>data->integrity) status=STATUS_ACCESS_DENIED;
        else data->integrity=sid.sid.SubAuthority[0];
    }
    if (!status) data->modified=new_token_luid();
done:
    end_mapping();
    return status;
}

static NTSTATUS guest_token_integrity(const struct guest_token_data *data,uintptr_t output,
                                      unsigned capacity,uintptr_t returned)
{
    struct {
        SID_AND_ATTRIBUTES label;
        SID sid;
    } info={0};
    info.label.Sid=(void *)(output+offsetof(typeof(info),sid));
    info.label.Attributes=SE_GROUP_INTEGRITY|SE_GROUP_INTEGRITY_ENABLED;
    info.sid=(SID){SID_REVISION,1,SECURITY_MANDATORY_LABEL_AUTHORITY,{data->integrity}};
    return guest_token_copy(output,capacity,returned,&info,offsetof(typeof(info),sid)+sizeof(SID));
}

static NTSTATUS guest_token_user(const struct guest_token_data *data,BOOL owner,uintptr_t output,
                                 unsigned capacity,uintptr_t returned)
{
    const struct guest_sid *sid=&guest_account_sids[0];
    struct { TOKEN_USER user; struct guest_sid sid; } info={0};
    unsigned size=owner ? sizeof(TOKEN_OWNER) : sizeof(TOKEN_USER);
    info.user.User.Sid=(void *)(output+size);
    if (!owner && (data->deny_only&1)) info.user.User.Attributes=SE_GROUP_USE_FOR_DENY_ONLY;
    __builtin_memcpy((BYTE *)&info+size,sid,guest_sid_size(sid));
    return guest_token_copy(output,capacity,returned,&info,size+guest_sid_size(sid));
}

/* The SID pointers address the caller's copy, never Wasm working memory. */
static NTSTATUS guest_token_groups(const struct guest_token_data *data,unsigned kind,
                                   uintptr_t output,unsigned capacity,uintptr_t returned)
{
    struct { DWORD count; SID_AND_ATTRIBUTES items[TOKEN_RESTRICT_LIMIT]; struct guest_sid sids[TOKEN_RESTRICT_LIMIT]; }
        info={0};
    BOOL restricted=kind==TokenRestrictedSids;
    unsigned logon=ARRAY_SIZE(guest_account_sids)-1;
    info.count=restricted ? data->restricted_count : kind==TokenLogonSid ? 1 : logon;
    unsigned offset=offsetof(typeof(info),items)+sizeof(SID_AND_ATTRIBUTES)*info.count;
    for (unsigned i=0;i<info.count;i++) {
        unsigned index=kind==TokenLogonSid ? logon : i+1;
        const struct guest_sid *sid=restricted ? &data->restricted[i] : &guest_account_sids[index];
        info.items[i].Sid=(void *)(output+offset);
        info.items[i].Attributes=(!restricted && (data->deny_only&(1u<<index))) ? SE_GROUP_USE_FOR_DENY_ONLY :
            SE_GROUP_MANDATORY|SE_GROUP_ENABLED_BY_DEFAULT|SE_GROUP_ENABLED;
        if (!restricted && index==logon) info.items[i].Attributes|=SE_GROUP_LOGON_ID;
        unsigned bytes=guest_sid_size(sid);
        __builtin_memcpy((BYTE *)&info+offset,sid,bytes);
        offset+=bytes;
    }
    return guest_token_copy(output,capacity,returned,&info,offset);
}

static NTSTATUS guest_token_default_dacl(const struct guest_token_data *data,uintptr_t output,
                                         unsigned capacity,uintptr_t returned)
{
    struct { TOKEN_DEFAULT_DACL header; BYTE acl[sizeof(data->dacl)]; } info={0};
    if (data->dacl_bytes) {
        info.header.DefaultDacl=(ACL *)(output+sizeof(info.header));
        __builtin_memcpy(info.acl,data->dacl,data->dacl_bytes);
    }
    return guest_token_copy(output,capacity,returned,&info,sizeof(info.header)+data->dacl_bytes);
}

static NTSTATUS guest_token_query_access(uint64_t handle,unsigned *level,const struct guest_token_data **data)
{
    if (handle==(uint64_t)-4 || handle==(uint64_t)-5 || handle==(uint64_t)-6) {
        if (handle!=(uint64_t)-4 && guest_impersonation_level()==SecurityAnonymous+1)
            return STATUS_CANT_OPEN_ANONYMOUS;
        const struct guest_token_state *thread=handle==(uint64_t)-4 ? NULL : *thread_token_address();
        if (!thread && handle==(uint64_t)-5) return STATUS_NO_TOKEN;
        if (level && thread) *level=SecurityImpersonation+1;
        if (data) *data=thread ? &thread->data : &guest_primary.data;
        return STATUS_SUCCESS;
    }
    const struct guest_query_token *token=find_guest_token(handle);
    if (!token) return STATUS_INVALID_HANDLE;
    if (level) *level=token->level;
    if (data) *data=&token->state->data;
    return token->access&TOKEN_QUERY ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
}

uint32_t check_guest_token_privileges(uint64_t handle, uintptr_t privileges, uintptr_t result)
{
    begin_mapping();
    const struct guest_token_data *data;
    NTSTATUS status=guest_token_query_access(handle,NULL,&data);
    if (status) goto done;
    const size_t header_size=offsetof(PRIVILEGE_SET,Privilege);
    struct { DWORD count, control; } request;
    status=STATUS_ACCESS_VIOLATION;
    if (!guest_can_access(privileges,header_size,READ) ||
        !guest_can_access(result,sizeof(BOOLEAN),WRITE)) goto done;
    guest_read(&request,privileges,header_size);
    status=STATUS_INVALID_PARAMETER;
    if (request.count>256 || (request.control&~PRIVILEGE_SET_ALL_NECESSARY)) goto done;
    status=STATUS_ACCESS_VIOLATION;
    const uintptr_t entries=privileges+header_size;
    if (request.count && !guest_can_access(entries,request.count*sizeof(LUID_AND_ATTRIBUTES),READ|WRITE)) goto done;
    unsigned enabled=0;
    for (unsigned i=0;i<request.count;++i) {
        const uintptr_t entry=entries+i*sizeof(LUID_AND_ATTRIBUTES);
        LUID_AND_ATTRIBUTES privilege;
        guest_read(&privilege,entry,sizeof(privilege));
        if ((data->privilege&SE_PRIVILEGE_ENABLED) && privilege.Luid.LowPart==23 && !privilege.Luid.HighPart) {
            privilege.Attributes|=SE_PRIVILEGE_USED_FOR_ACCESS;
            guest_write(entry,&privilege,sizeof(privilege));
            ++enabled;
        }
    }
    const BOOLEAN allowed=request.control&PRIVILEGE_SET_ALL_NECESSARY ? enabled==request.count : enabled!=0;
    guest_write(result,&allowed,sizeof(allowed));
    status=STATUS_SUCCESS;
done:
    end_mapping();
    return status;
}

uint32_t check_guest_sandboxed_token(uint64_t handle, uintptr_t output)
{
    begin_mapping();
    NTSTATUS status=STATUS_ACCESS_VIOLATION;
    if (guest_can_access(output,1,WRITE)) {
        const BOOLEAN sandboxed=FALSE;
        guest_write(output,&sandboxed,sizeof(sandboxed));
        status=guest_token_query_access(handle ? handle : (uint64_t)-6,NULL,NULL);
    }
    end_mapping();
    return status;
}

uint32_t query_guest_token(uint64_t handle, unsigned kind, uintptr_t output, unsigned capacity, uintptr_t returned)
{
    begin_mapping();
    unsigned level=0;
    const struct guest_token_data *data;
    NTSTATUS status=guest_token_query_access(handle,&level,&data);
    if (!status) {
        status=STATUS_NOT_SUPPORTED;
        if (kind==TokenElevation || kind==TokenElevationType) {
            /* The guest desktop uses an ordinary account with no linked admin token. */
            const DWORD value=kind==TokenElevation ? 0 : TokenElevationTypeDefault;
            status=guest_token_copy(output,capacity,returned,&value,sizeof(value));
        }
        else if (kind==TokenGroups || kind==TokenRestrictedSids || kind==TokenLogonSid)
            status=guest_token_groups(data,kind,output,capacity,returned);
        else if (kind==TokenIntegrityLevel) status=guest_token_integrity(data,output,capacity,returned);
        else if (kind==TokenUser || kind==TokenOwner)
            status=guest_token_user(data,kind==TokenOwner,output,capacity,returned);
        else if (kind==TokenDefaultDacl) status=guest_token_default_dacl(data,output,capacity,returned);
        else if (kind==TokenPrivileges) {
            const TOKEN_PRIVILEGES privileges={!(data->privilege&SE_PRIVILEGE_REMOVED),{{{23,0},data->privilege}}};
            status=guest_token_copy(output,capacity,returned,&privileges,privileges.PrivilegeCount ? sizeof(privileges) : 4);
        }
        else if (kind==TokenMandatoryPolicy || kind==TokenHasRestrictions || kind==TokenIsRestricted) {
            DWORD result=kind==TokenMandatoryPolicy ? data->mandatory :
                kind==TokenHasRestrictions ? data->filtered : !!data->restricted_count;
            status=guest_token_copy(output,capacity,returned,&result,4);
        }
        else if (kind==TokenStatistics) {
            if (!data->id.LowPart && data==&guest_primary.data)
                guest_primary.data.id=guest_primary.data.modified=new_token_luid();
            const TOKEN_STATISTICS stats={
                .TokenId=data->id,.AuthenticationId={1,0},.ExpirationTime.QuadPart=INT64_MAX,
                .TokenType=level ? TokenImpersonation : TokenPrimary,
                .ImpersonationLevel=level ? level-1 : SecurityAnonymous,
                .DynamicCharged=sizeof(data->dacl),.DynamicAvailable=sizeof(data->dacl)-data->dacl_bytes,
                .GroupCount=ARRAY_SIZE(guest_account_sids)-1,
                .PrivilegeCount=!(data->privilege&SE_PRIVILEGE_REMOVED),.ModifiedId=data->modified
            };
            status=guest_token_copy(output,capacity,returned,&stats,sizeof(stats));
        }
        else if (kind==TokenType) {
            const TOKEN_TYPE type=level ? TokenImpersonation : TokenPrimary;
            status=guest_token_copy(output,capacity,returned,&type,sizeof(type));
        } else if (kind==TokenImpersonationLevel) {
            if (level) {
                --level;
                status=guest_token_copy(output,capacity,returned,&level,sizeof(level));
            } else status=STATUS_INVALID_PARAMETER;
        }
        else if (kind==TokenSessionId || kind==TokenIsAppContainer ||
            kind==TokenPrivateNameSpace ||
            kind==TokenBnoIsolation || kind==TokenIsSandboxed) {
            const ULONG needed=kind==TokenBnoIsolation ? 16 : 4;
            /* No nested BNO isolation inside this isolated guest server. */
            const uint64_t metadata[2]={0,0};
            status=STATUS_ACCESS_VIOLATION;
            if ((!returned || guest_can_access(returned,4,WRITE)) &&
                (capacity<needed || guest_can_access(output,needed,WRITE))) {
                if (returned) guest_write(returned,&needed,4);
                status=STATUS_BUFFER_TOO_SMALL;
                if (capacity>=needed) {
                    guest_write(output,metadata,needed);
                    status=STATUS_SUCCESS;
                }
            }
        }
    }
    end_mapping();
    return status;
}

__attribute__((export_name("validate_guest_process_token")))
uint32_t validate_guest_process_token(uint64_t handle)
{
    begin_mapping();
    const struct guest_query_token *token=find_guest_token(handle);
    const unsigned required=TOKEN_QUERY|TOKEN_DUPLICATE|TOKEN_ASSIGN_PRIMARY;
    const NTSTATUS status=!token ? STATUS_INVALID_HANDLE :
        (!token->level && (token->access&required)==required ?
         STATUS_SUCCESS : STATUS_ACCESS_DENIED);
    end_mapping();
    return status;
}

/* The broker copies only the value fields of the primary token. No Wasm
 * pointer or open handle is transferable to the child's address space. */
__attribute__((export_name("tokenDataSize"))) unsigned token_data_size(void)
{
    return sizeof(struct guest_token_data);
}

__attribute__((export_name("launchToken"))) uintptr_t launch_token(uint64_t handle)
{
    if (!handle) return (uintptr_t)&guest_primary.data;
    const struct guest_query_token *token=find_guest_token(handle);
    const unsigned required=TOKEN_QUERY|TOKEN_DUPLICATE|TOKEN_ASSIGN_PRIMARY;
    if (!token || token->level || (token->access&required)!=required) return 0;
    return (uintptr_t)&token->state->data;
}

uint32_t close_guest_query_token(uint64_t handle)
{
    begin_mapping();
    struct guest_query_token **slot=&guest_query_tokens;
    while (*slot && (*slot)->handle!=handle) slot=&(*slot)->next;
    struct guest_query_token *token=*slot;
    if (token) {
        *slot=token->next;
        release_guest_token(token->state);
        vm_release_frames(token,PAGE);
    }
    end_mapping();
    return token ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}
