/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../guest-token-data.h"

static struct guest_token_data display_token;
EXPORT("displayToken") void *display_token_buffer(void) { return &display_token; }
EXPORT("displayTokenSize") unsigned display_token_size(void) { return sizeof(display_token); }

/* The mappings used by Wine's winstation_type and desktop_type. */
static const GENERIC_MAPPING station_mapping={
    STANDARD_RIGHTS_READ|WINSTA_READSCREEN|WINSTA_ENUMERATE|WINSTA_READATTRIBUTES|WINSTA_ENUMDESKTOPS,
    STANDARD_RIGHTS_WRITE|WINSTA_WRITEATTRIBUTES|WINSTA_CREATEDESKTOP|WINSTA_ACCESSCLIPBOARD,
    STANDARD_RIGHTS_EXECUTE|WINSTA_ACCESSGLOBALATOMS|WINSTA_EXITWINDOWS,
    STANDARD_RIGHTS_REQUIRED|WINSTA_ALL_ACCESS
};
static const GENERIC_MAPPING desktop_mapping={
    STANDARD_RIGHTS_READ|DESKTOP_ENUMERATE|DESKTOP_READOBJECTS,
    STANDARD_RIGHTS_WRITE|DESKTOP_WRITEOBJECTS|DESKTOP_JOURNALPLAYBACK|DESKTOP_JOURNALRECORD|
        DESKTOP_HOOKCONTROL|DESKTOP_CREATEMENU|DESKTOP_CREATEWINDOW,
    STANDARD_RIGHTS_EXECUTE|DESKTOP_SWITCHDESKTOP,
    STANDARD_RIGHTS_REQUIRED|0x1ff
};

static unsigned display_map_access(const GENERIC_MAPPING *map,unsigned mask)
{
    if (mask&GENERIC_READ) mask|=map->GenericRead;
    if (mask&GENERIC_WRITE) mask|=map->GenericWrite;
    if (mask&GENERIC_EXECUTE) mask|=map->GenericExecute;
    if (mask&GENERIC_ALL) mask|=map->GenericAll;
    return mask&~(GENERIC_READ|GENERIC_WRITE|GENERIC_EXECUTE|GENERIC_ALL);
}

static int display_sid_matches(const SID *sid,int deny,int restricted)
{
    const struct guest_sid *list=restricted ? display_token.restricted : guest_account_sids;
    const unsigned count=restricted ? display_token.restricted_count : ARRAY_SIZE(guest_account_sids);
    unsigned length=offsetof(SID,SubAuthority)+sid->SubAuthorityCount*sizeof(DWORD);
    for (unsigned i=0;i<count;i++) {
        if (!restricted && !deny && (display_token.deny_only&(1u<<i))) continue;
        if (!memcmp(&list[i],sid,length)) return 1;
    }
    return 0;
}

/* Evaluate the stored descriptor, never the descriptor supplied on reopen.
 * Validate self-relative offsets and variable-length SID/ACE bounds before
 * reading them. Unknown ACE types cannot grant access. */
static unsigned display_acl(const struct private_display *entry,DWORD offset,
                            const GENERIC_MAPPING *map,int label,int restricted,unsigned *permit)
{
    if (!offset) return ERROR_SUCCESS;
    if ((offset&3) || offset<sizeof(SECURITY_DESCRIPTOR_RELATIVE) || offset>entry->bytes-sizeof(ACL))
        return ERROR_INVALID_SECURITY_DESCR;
    const ACL *acl=(const ACL *)(entry->descriptor+offset);
    if (acl->AclSize<sizeof(*acl) || acl->AclSize>entry->bytes-offset) return ERROR_INVALID_ACL;
    unsigned pos=sizeof(*acl),allow=0,deny=0;
    for (unsigned i=0;i<acl->AceCount;i++) {
        const ACCESS_ALLOWED_ACE *ace=(const void *)((const BYTE *)acl+pos);
        const unsigned fixed=offsetof(ACCESS_ALLOWED_ACE,SidStart)+offsetof(SID,SubAuthority);
        if (acl->AclSize-pos<fixed || (ace->Header.AceSize&3) || ace->Header.AceSize>acl->AclSize-pos ||
            ace->Header.AceSize<fixed) return ERROR_INVALID_ACL;
        pos+=ace->Header.AceSize;
        if (ace->Header.AceFlags&INHERIT_ONLY_ACE) continue;
        const SID *sid=(const SID *)&ace->SidStart;
        if (sid->Revision!=SID_REVISION || sid->SubAuthorityCount>SID_MAX_SUB_AUTHORITIES ||
            fixed+sid->SubAuthorityCount*sizeof(DWORD)>ace->Header.AceSize) return ERROR_INVALID_ACL;
        unsigned type=ace->Header.AceType;
        if (label) {
            const SID_IDENTIFIER_AUTHORITY authority=SECURITY_MANDATORY_LABEL_AUTHORITY;
            if (type!=SYSTEM_MANDATORY_LABEL_ACE_TYPE || sid->SubAuthorityCount!=1 ||
                memcmp(&sid->IdentifierAuthority,&authority,sizeof(authority))) return ERROR_NOT_SUPPORTED;
            if (display_token.integrity>=sid->SubAuthority[0]) continue;
            if (ace->Mask&SYSTEM_MANDATORY_LABEL_NO_WRITE_UP)
                *permit&=~((map->GenericWrite&~READ_CONTROL)|WRITE_DAC|WRITE_OWNER|DELETE);
            if (ace->Mask&SYSTEM_MANDATORY_LABEL_NO_READ_UP) *permit&=~map->GenericRead;
            if (ace->Mask&SYSTEM_MANDATORY_LABEL_NO_EXECUTE_UP) *permit&=~map->GenericExecute;
        } else {
            if (type!=ACCESS_ALLOWED_ACE_TYPE && type!=ACCESS_DENIED_ACE_TYPE) return ERROR_NOT_SUPPORTED;
            if (!display_sid_matches(sid,type==ACCESS_DENIED_ACE_TYPE,restricted)) continue;
            unsigned mask=display_map_access(map,ace->Mask);
            if (type==ACCESS_DENIED_ACE_TYPE) deny|=mask&~allow;
            else allow|=mask&~deny;
        }
    }
    if (!label) *permit&=allow;
    return ERROR_SUCCESS;
}

static unsigned reopen_display(struct private_display *entry,const GENERIC_MAPPING *map,
                               unsigned access,unsigned attrs)
{
    unsigned permit=map->GenericAll;
    if (display_token.restricted_count>TOKEN_RESTRICT_LIMIT) return ERROR_INVALID_PARAMETER;
    if (entry->bytes) {
        const SECURITY_DESCRIPTOR_RELATIVE *sd=(const void *)entry->descriptor;
        if (entry->bytes<sizeof(*sd) || sd->Revision!=SECURITY_DESCRIPTOR_REVISION ||
            !(sd->Control&SE_SELF_RELATIVE)) return ERROR_INVALID_SECURITY_DESCR;
        if (sd->Control&SE_DACL_PRESENT) {
            for (unsigned pass=0;pass<(display_token.restricted_count ? 2u : 1u);pass++) {
                unsigned err=display_acl(entry,sd->Dacl,map,0,pass,&permit);
                if (err) return err;
            }
        }
        if (sd->Control&SE_SACL_PRESENT) {
            unsigned err=display_acl(entry,sd->Sacl,map,1,0,&permit);
            if (err) return err;
        }
    }
    if ((access&~(permit|MAXIMUM_ALLOWED)) || (!permit && (access&MAXIMUM_ALLOWED))) return ERROR_ACCESS_DENIED;
    if (access&MAXIMUM_ALLOWED) access=permit;
    result[0]=alloc_handle_no_access_check(current->process,entry,access,attrs&OBJ_INHERIT);
    return result[0] ? ERROR_SUCCESS : ERROR_NOT_ENOUGH_MEMORY;
}
