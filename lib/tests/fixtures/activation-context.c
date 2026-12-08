#include <windows.h>
#include <winternl.h>

NTSYSAPI LONG NTAPI RtlCreateActivationContext(void **, const void *);
NTSYSAPI LONG NTAPI RtlFindActivationContextSectionString(ULONG, const GUID *, ULONG,
                                                        const UNICODE_STRING *, void *);
NTSYSAPI LONG NTAPI RtlActivateActivationContext(ULONG, void *, ULONG_PTR *);
NTSYSAPI void NTAPI RtlDeactivateActivationContext(ULONG, ULONG_PTR);
NTSYSAPI LONG NTAPI RtlGetActiveActivationContext(void **);
NTSYSAPI void NTAPI RtlReleaseActivationContext(void *);

static LONG find(const WCHAR *name, USHORT length, ACTCTX_SECTION_KEYED_DATA *data)
{
    UNICODE_STRING key = {length, length, (WCHAR *)name};
    return RtlFindActivationContextSectionString(FIND_ACTCTX_SECTION_KEY_RETURN_HACTCTX, 0,
              ACTIVATION_CONTEXT_SECTION_WINDOW_CLASS_REDIRECTION, &key, data);
}
#define FIND(name, out) find(L##name, sizeof(L##name) - sizeof(WCHAR), out)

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
    if (RtlActivateActivationContext(0, context, &cookie) || !cookie) ExitProcess(5);
    RtlReleaseActivationContext(context);
    if (RtlGetActiveActivationContext(&active) || active != context) ExitProcess(6);
    RtlReleaseActivationContext(active);
    if (FIND("Execute.ActivationClass", &data) || data.hActCtx != context) ExitProcess(7);
    RtlReleaseActivationContext(data.hActCtx);
    RtlDeactivateActivationContext(0, cookie);
    if (RtlGetActiveActivationContext(&active) || active) ExitProcess(8);
    if (FIND("Execute.ActivationClass", &data) || data.hActCtx == context) ExitProcess(9);
    RtlReleaseActivationContext(data.hActCtx);
    ExitProcess(42);
}
