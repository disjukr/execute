/* Explicit single-participant COM laboratory, built as a separate DLL.
 * No ambient apartment discovery, implicit MTA or context objects. */
static volatile LONG apartment_fixture_owner;

static BOOL apartment_fixture_is_owner(void)
{
    LONG owner=InterlockedCompareExchange(&apartment_fixture_owner,0,0);
    return owner && (DWORD)owner==GetCurrentThreadId();
}

HRESULT WINAPI ExecuteClaimComApartmentFixture(void)
{
    DWORD tid=GetCurrentThreadId();
    if (!tid) return E_FAIL;
    LONG owner=InterlockedCompareExchange(&apartment_fixture_owner,(LONG)tid,0);
    return !owner ? S_OK : (DWORD)owner==tid ? S_FALSE : E_NOTIMPL;
}

HRESULT WINAPI CoInitializeEx(void *reserved,DWORD model)
{
    if (!apartment_fixture_is_owner()) return E_NOTIMPL;
    if (reserved || model&~(COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE|COINIT_SPEED_OVER_MEMORY))
        return E_INVALIDARG;
    return enter_explicit_apartment(model&COINIT_APARTMENTTHREADED ?
        RO_INIT_SINGLETHREADED : RO_INIT_MULTITHREADED);
}

void WINAPI CoUninitialize(void)
{
    if (apartment_fixture_is_owner()) leave_explicit_apartment();
}

HRESULT WINAPI CoGetApartmentType(APTTYPE *type,APTTYPEQUALIFIER *qualifier)
{
    if (!type || !qualifier) return E_INVALIDARG;
    if (!apartment_fixture_is_owner()) return E_NOTIMPL;
    uintptr_t state=explicit_apartment_state();
    /* In this lease model no other guest thread participates. A live STA
     * created by this thread is therefore the first STA; no guess about any
     * process state outside the opted-in fixture is made. */
    *qualifier=APTTYPEQUALIFIER_NONE;
    *type=!state ? APTTYPE_CURRENT : state&1 ? APTTYPE_MTA : APTTYPE_MAINSTA;
    return state ? S_OK : CO_E_NOTINITIALIZED;
}
