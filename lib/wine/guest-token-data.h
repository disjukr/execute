/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The effective access token passed between the process and Wine server
 * contains only guest identifiers and self-contained, fixed-width data. */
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
static const struct guest_sid guest_account_sids[]={
    {{SID_REVISION,5,SECURITY_NT_AUTHORITY,{SECURITY_NT_NON_UNIQUE}},{0,0,0,1000}},
    {{SID_REVISION,1,SECURITY_WORLD_SID_AUTHORITY,{SECURITY_WORLD_RID}}},
    {{SID_REVISION,1,SECURITY_NT_AUTHORITY,{SECURITY_INTERACTIVE_RID}}},
    {{SID_REVISION,2,SECURITY_NT_AUTHORITY,{SECURITY_BUILTIN_DOMAIN_RID}},{DOMAIN_ALIAS_RID_USERS}},
    {{SID_REVISION,3,SECURITY_NT_AUTHORITY,{SECURITY_LOGON_IDS_RID}},{0,1}}
};
