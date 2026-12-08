typedef unsigned char BYTE;
typedef unsigned short USHORT;
typedef unsigned ULONG;
typedef struct { BYTE revision, count, authority[6]; ULONG rid; } Sid;
typedef struct { BYTE revision, padding; USHORT size, count, reserved; } Acl;
typedef struct {
    BYTE revision, reserved;
    USHORT control;
    const Sid *owner, *group;
    const Acl *sacl, *dacl;
} Absolute;
typedef struct {
    BYTE revision, reserved;
    USHORT control;
    ULONG owner, group, sacl, dacl;
} Relative;
typedef struct { Relative desc; Sid owner, group; Acl sacl, dacl; } Packed;

#define IMPORT(type) __declspec(dllimport) type __stdcall
IMPORT(ULONG) RtlCreateSecurityDescriptor(void *, ULONG);
IMPORT(BYTE) RtlValidSecurityDescriptor(const void *);
IMPORT(ULONG) RtlLengthSecurityDescriptor(const void *);
IMPORT(ULONG) RtlGetOwnerSecurityDescriptor(const void *, const Sid **, BYTE *);
IMPORT(ULONG) RtlSetOwnerSecurityDescriptor(void *, const Sid *, BYTE);
IMPORT(ULONG) RtlGetGroupSecurityDescriptor(const void *, const Sid **, BYTE *);
IMPORT(ULONG) RtlSetGroupSecurityDescriptor(void *, const Sid *, BYTE);
IMPORT(ULONG) RtlGetDaclSecurityDescriptor(const void *, BYTE *, const Acl **, BYTE *);
IMPORT(ULONG) RtlSetDaclSecurityDescriptor(void *, BYTE, const Acl *, BYTE);
IMPORT(ULONG) RtlGetSaclSecurityDescriptor(const void *, BYTE *, const Acl **, BYTE *);
IMPORT(ULONG) RtlSetSaclSecurityDescriptor(void *, BYTE, const Acl *, BYTE);
IMPORT(ULONG) RtlGetControlSecurityDescriptor(const void *, USHORT *, ULONG *);
IMPORT(ULONG) RtlSetControlSecurityDescriptor(void *, USHORT, USHORT);
IMPORT(void) ExitProcess(ULONG);

#define OWNER_DEFAULTED 0x0001u
#define GROUP_DEFAULTED 0x0002u
#define DACL_PRESENT 0x0004u
#define DACL_DEFAULTED 0x0008u
#define SACL_PRESENT 0x0010u
#define SACL_DEFAULTED 0x0020u
#define DACL_PROTECTED 0x1000u
#define SELF_RELATIVE 0x8000u
#define UNKNOWN_REVISION 0xc0000058u
#define INVALID_PARAMETER 0xc000000du
#define INVALID_SECURITY_DESCR 0xc0000079u

void start(void)
{
    static const Sid owner = {1, 1, {0,0,0,0,0,5}, 21};
    static const Sid group = {1, 1, {0,0,0,0,0,5}, 32};
    static const Acl empty_acl = {2, 0, sizeof(Acl), 0, 0};
    Absolute sd;
    sd.revision = 3;
    if (RtlCreateSecurityDescriptor(&sd, 2) != UNKNOWN_REVISION || sd.revision != 3 ||
        RtlValidSecurityDescriptor(&sd) || RtlValidSecurityDescriptor(0) ||
        RtlLengthSecurityDescriptor(0)) ExitProcess(1);

    const Sid *found_sid;
    const Acl *found_acl;
    BYTE present, def;
    ULONG rev;
    USHORT control;
    if (RtlCreateSecurityDescriptor(&sd, 1) || !RtlValidSecurityDescriptor(&sd) ||
        RtlLengthSecurityDescriptor(&sd) != sizeof(sd) ||
        RtlGetControlSecurityDescriptor(&sd, &control, &rev) || rev != 1 || control ||
        sd.owner || sd.group || sd.sacl || sd.dacl) ExitProcess(2);
    if (RtlSetOwnerSecurityDescriptor(&sd, &owner, 1) ||
        RtlSetGroupSecurityDescriptor(&sd, &group, 0) ||
        RtlGetOwnerSecurityDescriptor(&sd, &found_sid, &def) || found_sid != &owner || def != 1 ||
        RtlGetGroupSecurityDescriptor(&sd, &found_sid, &def) || found_sid != &group || def)
        ExitProcess(3);
    if (RtlSetDaclSecurityDescriptor(&sd, 1, &empty_acl, 1) ||
        RtlSetSaclSecurityDescriptor(&sd, 1, &empty_acl, 0) ||
        RtlGetDaclSecurityDescriptor(&sd, &present, &found_acl, &def) ||
        present != 1 || found_acl != &empty_acl || def != 1 ||
        RtlGetSaclSecurityDescriptor(&sd, &present, &found_acl, &def) ||
        present != 1 || found_acl != &empty_acl || def ||
        RtlLengthSecurityDescriptor(&sd) != sizeof(sd) + 2 * (sizeof(Sid) + sizeof(Acl)))
        ExitProcess(4);
    if (RtlSetDaclSecurityDescriptor(&sd, 1, 0, 0) ||
        RtlGetDaclSecurityDescriptor(&sd, &present, &found_acl, &def) ||
        present != 1 || found_acl || def ||
        RtlSetDaclSecurityDescriptor(&sd, 0, &empty_acl, 1) ||
        RtlGetDaclSecurityDescriptor(&sd, &present, &found_acl, &def) || present || found_acl || def)
        ExitProcess(5);
    if (RtlSetControlSecurityDescriptor(&sd, DACL_PRESENT, DACL_PRESENT) != INVALID_PARAMETER ||
        RtlSetControlSecurityDescriptor(&sd, DACL_PROTECTED, DACL_PROTECTED) ||
        RtlGetControlSecurityDescriptor(&sd, &control, &rev) ||
        control != (OWNER_DEFAULTED | SACL_PRESENT | DACL_PROTECTED) ||
        RtlSetControlSecurityDescriptor(&sd, DACL_PROTECTED, 0) ||
        RtlGetControlSecurityDescriptor(&sd, &control, &rev) ||
        control != (OWNER_DEFAULTED | SACL_PRESENT)) ExitProcess(6);

    static const Packed packed = {
        {1, 0, SELF_RELATIVE | OWNER_DEFAULTED | GROUP_DEFAULTED | DACL_PRESENT |
               SACL_PRESENT | SACL_DEFAULTED,
            __builtin_offsetof(Packed, owner), __builtin_offsetof(Packed, group),
            __builtin_offsetof(Packed, sacl), __builtin_offsetof(Packed, dacl)},
        {1, 1, {0,0,0,0,0,5}, 42}, {1, 1, {0,0,0,0,0,5}, 77},
        {2, 0, sizeof(Acl), 0, 0}, {2, 0, sizeof(Acl), 0, 0}
    };
    if (RtlLengthSecurityDescriptor(&packed.desc) != sizeof(Packed) ||
        RtlGetOwnerSecurityDescriptor(&packed.desc, &found_sid, &def) ||
        found_sid != &packed.owner || def != 1 ||
        RtlGetGroupSecurityDescriptor(&packed.desc, &found_sid, &def) ||
        found_sid != &packed.group || def != 1) ExitProcess(7);
    if (RtlGetSaclSecurityDescriptor(&packed.desc, &present, &found_acl, &def) ||
        present != 1 || found_acl != &packed.sacl || def != 1 ||
        RtlGetDaclSecurityDescriptor(&packed.desc, &present, &found_acl, &def) ||
        present != 1 || found_acl != &packed.dacl || def) ExitProcess(8);
    if (RtlSetOwnerSecurityDescriptor((void *)&packed.desc, &owner, 0) != INVALID_SECURITY_DESCR ||
        RtlSetGroupSecurityDescriptor((void *)&packed.desc, &group, 0) != INVALID_SECURITY_DESCR ||
        RtlSetDaclSecurityDescriptor((void *)&packed.desc, 0, 0, 0) != INVALID_SECURITY_DESCR ||
        RtlSetSaclSecurityDescriptor((void *)&packed.desc, 0, 0, 0) != INVALID_SECURITY_DESCR)
        ExitProcess(9);
    ExitProcess(42);
}
