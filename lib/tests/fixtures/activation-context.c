#include <windows.h>
#include <winternl.h>

NTSYSAPI LONG NTAPI RtlCreateActivationContext(void **, const void *);
NTSYSAPI LONG NTAPI RtlFindActivationContextSectionString(ULONG, const GUID *, ULONG,
                                                        const UNICODE_STRING *, void *);
NTSYSAPI LONG NTAPI RtlFindActivationContextSectionGuid(ULONG, const GUID *, ULONG, const GUID *, void *);
struct _ACTIVATION_CONTEXT;
NTSYSAPI LONG NTAPI RtlQueryInformationActivationContext(ULONG, struct _ACTIVATION_CONTEXT *, void *,
                                                        ULONG, void *, SIZE_T, SIZE_T *);
NTSYSAPI LONG NTAPI RtlQueryInformationActiveActivationContext(ULONG, void *, SIZE_T, SIZE_T *);
NTSYSAPI LONG NTAPI RtlQueryActivationContextApplicationSettings(DWORD, struct _ACTIVATION_CONTEXT *,
                                                                const WCHAR *, const WCHAR *, WCHAR *,
                                                                SIZE_T, SIZE_T *);
NTSYSAPI LONG NTAPI RtlActivateActivationContext(ULONG, void *, ULONG_PTR *);
NTSYSAPI void NTAPI RtlDeactivateActivationContext(ULONG, ULONG_PTR);
NTSYSAPI LONG NTAPI RtlGetActiveActivationContext(void **);
NTSYSAPI void NTAPI RtlReleaseActivationContext(void *);
struct caller_frame {
    SIZE_T size;
    ULONG format;
    struct { void *previous, *context; ULONG flags; } frame;
    void *extra[4];
};
NTSYSAPI void *NTAPI RtlActivateActivationContextUnsafeFast(struct caller_frame *,void *);
NTSYSAPI void NTAPI RtlDeactivateActivationContextUnsafeFast(struct caller_frame *);

static LONG find(const WCHAR *name, USHORT length, ACTCTX_SECTION_KEYED_DATA *data)
{
    UNICODE_STRING key = {length, length, (WCHAR *)name};
    return RtlFindActivationContextSectionString(FIND_ACTCTX_SECTION_KEY_RETURN_HACTCTX, 0,
              ACTIVATION_CONTEXT_SECTION_WINDOW_CLASS_REDIRECTION, &key, data);
}
#define FIND(name, out) find(L##name, sizeof(L##name) - sizeof(WCHAR), out)

static const GUID com_class = {0x12345678, 0x1234, 0x5678, {0x12, 0x34, 0x11, 0x11, 0x22, 0x22, 0x33, 0x34}};

static LONG find_class(const GUID *id, ACTCTX_SECTION_KEYED_DATA *data)
{
    return RtlFindActivationContextSectionGuid(FIND_ACTCTX_SECTION_KEY_RETURN_HACTCTX, 0,
                                               ACTIVATION_CONTEXT_SECTION_COM_SERVER_REDIRECTION,
                                               id, data);
}

static void check_queries(void *context)
{
    union {
        ACTIVATION_CONTEXT_DETAILED_INFORMATION details;
        BYTE bytes[512];
    } output;
    const ACTIVATION_CONTEXT_DETAILED_INFORMATION *details = &output.details;
    static const WCHAR setting_ns[] = L"http://schemas.microsoft.com/SMI/2016/WindowsSettings";
    WCHAR result[6] = {0, 0, 0, 0, 0, 0x1234};
    SIZE_T needed = 0, returned = 0;
    struct { HANDLE handle; DWORD flags; } basic;

    if (RtlQueryInformationActiveActivationContext(ActivationContextBasicInformation,
                &basic, sizeof(basic), &needed) || needed != sizeof(basic) ||
        basic.handle != context || basic.flags) ExitProcess(12);
    RtlReleaseActivationContext(basic.handle);
    if (RtlQueryInformationActivationContext(0, 0, 0, ActivationContextDetailedInformation,
                0, 0, &needed) != (LONG)0xc0000023 || needed < sizeof(*details) ||
        needed > sizeof(output)) ExitProcess(13);
    if (RtlQueryInformationActivationContext(0, 0, 0, ActivationContextDetailedInformation,
                &output, sizeof(output), &returned) || returned != needed ||
        details->ulAssemblyCount != 1 || details->ulFormatVersion != 1 ||
        !details->lpAppDirPath || !details->ulAppDirPathChars ||
        details->lpAppDirPath[details->ulAppDirPathChars]) ExitProcess(14);
    if (RtlQueryInformationActivationContext(QUERY_ACTCTX_FLAG_ACTCTX_IS_HMODULE,
                (void *)1, 0, ActivationContextBasicInformation,
                &basic, sizeof(basic), &returned) != (LONG)0xc0000135 || returned) ExitProcess(21);

    if (RtlQueryActivationContextApplicationSettings(0, context, setting_ns, L"dpiAwareness",
                result, 3, &needed) != (LONG)0xc0000023 || needed != 5 || result[0]) ExitProcess(15);
    if (RtlQueryActivationContextApplicationSettings(0, context, setting_ns, L"dpiAwareness",
                result, 5, &returned) || returned != needed || result[0] != 't' || result[1] != 'r' ||
        result[2] != 'u' || result[3] != 'e' || result[4] || result[5] != 0x1234) ExitProcess(16);
    if (RtlQueryActivationContextApplicationSettings(0, 0, 0, L"dpiAwareness",
                result, 5, &returned) != (LONG)0xc0150008) ExitProcess(17);
}

static void check_class(void *context)
{
    ACTCTX_SECTION_KEYED_DATA data = {.cbSize = sizeof(data)};
    GUID missing = com_class;
    ++missing.Data1;

    if (find_class(&missing, &data) != (LONG)0xc0150008) ExitProcess(18);
    if (find_class(&com_class, &data) || !data.lpData || data.hActCtx != context ||
        data.ulDataFormatVersion != 1 || data.ulAssemblyRosterIndex != 1) ExitProcess(19);
    /* The COM section carries a generated alias in addition to the original CLSID. */
    const struct { ULONG size, flags, model; GUID clsid, alias; } *redirect = data.lpData;
    if (data.ulLength < sizeof(*redirect) || redirect->clsid.Data1 != com_class.Data1 ||
        redirect->clsid.Data4[7] != com_class.Data4[7] || (redirect->alias.Data3 >> 12) != 4 ||
        (redirect->alias.Data4[0] >> 6) != 2) ExitProcess(20);
    GUID alias = redirect->alias;
    RtlReleaseActivationContext(data.hActCtx);
    if (find_class(&alias, &data) || data.lpData != redirect || data.hActCtx != context)
        ExitProcess(22);
    RtlReleaseActivationContext(data.hActCtx);
}

void start(void)
{
    ACTCTX_SECTION_KEYED_DATA data = {.cbSize = sizeof(data)};
    void *active = (void *)1;
    if (RtlGetActiveActivationContext(&active) || active) ExitProcess(1);
    if (FIND("missing", &data) != (LONG)0xc0150008) ExitProcess(2); /* STATUS_SXS_KEY_NOT_FOUND */
    if (FIND("execute.activationclass", &data) || !data.hActCtx || !data.lpData ||
        data.ulDataFormatVersion != 1 || data.ulAssemblyRosterIndex != 1) ExitProcess(3);
    const struct { ULONG size, reserved, name_length, name_offset; } *redirection = data.lpData;
    static const WCHAR expected[] = L"12.34.56.78!Execute.ActivationClass";
    if (redirection->name_length != sizeof(expected) - sizeof(WCHAR) ||
        redirection->name_offset > data.ulLength ||
        sizeof(expected) > data.ulLength - redirection->name_offset) ExitProcess(10);
    const WCHAR *actual = (const WCHAR *)((const BYTE *)data.lpData + redirection->name_offset);
    for (unsigned i = 0; i < sizeof(expected) / sizeof(*expected); ++i)
        if (actual[i] != expected[i]) ExitProcess(11);
    RtlReleaseActivationContext(data.hActCtx);

    ACTCTXW spec = {.cbSize = sizeof(spec),
        .dwFlags = ACTCTX_FLAG_HMODULE_VALID | ACTCTX_FLAG_RESOURCE_NAME_VALID,
        .lpResourceName = MAKEINTRESOURCEW(1), .hModule = GetModuleHandleW(0)};
    void *context = 0;
    ULONG_PTR cookie = 0;
    if (RtlCreateActivationContext(&context, &spec) || !context) ExitProcess(4);
    struct caller_frame outer={sizeof(outer),1}, inner={sizeof(inner),1};
    if (RtlActivateActivationContextUnsafeFast(&outer,context)!=&outer.frame ||
        RtlActivateActivationContextUnsafeFast(&inner,context)!=&inner.frame ||
        inner.frame.previous!=&outer.frame || inner.frame.context!=context) ExitProcess(31);
    RtlDeactivateActivationContextUnsafeFast(&inner);
    if (RtlGetActiveActivationContext(&active) || active!=context) ExitProcess(32);
    RtlReleaseActivationContext(active);
    RtlDeactivateActivationContextUnsafeFast(&outer);
    if (RtlGetActiveActivationContext(&active) || active) ExitProcess(33);
    RtlDeactivateActivationContext(0, 0);
    if (RtlActivateActivationContext(0, context, &cookie) || !cookie) ExitProcess(5);
    RtlDeactivateActivationContext(1, 0);
    RtlReleaseActivationContext(context);
    if (RtlGetActiveActivationContext(&active) || active != context) ExitProcess(6);
    RtlReleaseActivationContext(active);
    if (FIND("Execute.ActivationClass", &data) || data.hActCtx != context) ExitProcess(7);
    check_queries(context);
    check_class(context);
    RtlReleaseActivationContext(data.hActCtx);
    RtlDeactivateActivationContext(0, cookie);
    if (RtlGetActiveActivationContext(&active) || active) ExitProcess(8);
    if (FIND("Execute.ActivationClass", &data) || data.hActCtx == context) ExitProcess(9);
    RtlReleaseActivationContext(data.hActCtx);
    ExitProcess(42);
}
