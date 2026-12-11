static void check_identification_token(void)
{
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll"), advapi = LoadLibraryW(L"advapi32.dll");
    BOOL (WINAPI *open_token)(HANDLE, DWORD, BOOL, HANDLE *) =
        (void *)GetProcAddress(kernel, "OpenThreadToken");
    BOOL (WINAPI *query_token)(HANDLE, TOKEN_INFORMATION_CLASS, void *, DWORD, DWORD *) =
        (void *)GetProcAddress(kernel, "GetTokenInformation");
    BOOL (WINAPI *revert)(void) = (void *)GetProcAddress(advapi, "RevertToSelf");
    BOOL (WINAPI *set_token)(HANDLE *, HANDLE) = (void *)GetProcAddress(kernel, "SetThreadToken");
    HANDLE token = NULL, rejected = NULL;
    DWORD level = 0, type = 0, size;
    union {
        TOKEN_USER user;
        BYTE bytes[64];
    } user;

    if (!open_token || !query_token || !revert ||
        (FARPROC)open_token != GetProcAddress(advapi, "OpenThreadToken") ||
        (FARPROC)revert != GetProcAddress(kernel, "RevertToSelf"))
        ExitProcess(445);
    if (!open_token(GetCurrentThread(), TOKEN_QUERY, TRUE, &token) || !token ||
        open_token(GetCurrentThread(), TOKEN_QUERY | TOKEN_DUPLICATE, TRUE, &rejected) ||
        GetLastError() != ERROR_ACCESS_DENIED || rejected)
        ExitProcess(446);
    if (!query_token(token, TokenType, &type, sizeof(type), &size) || type != TokenImpersonation ||
        size != sizeof(type) || !query_token(token, TokenImpersonationLevel, &level, sizeof(level), &size) ||
        level != SecurityIdentification || size != sizeof(level))
        ExitProcess(447);
    if (query_token(token, TokenUser, NULL, 0, &size) || GetLastError() != ERROR_INSUFFICIENT_BUFFER ||
        size != 44 || !query_token(token, TokenUser, &user, sizeof(user), &size) || size != 44)
        ExitProcess(448);
    const SID *sid = user.user.User.Sid;
    const DWORD *sub = &sid->SubAuthority[0];
    if ((const BYTE *)sid != user.bytes + sizeof(TOKEN_USER) || user.user.User.Attributes ||
        sid->Revision != 1 || sid->SubAuthorityCount != 5 || sid->IdentifierAuthority.Value[5] != 5 ||
        sub[0] != 21 || sub[1] || sub[2] || sub[3] || sub[4] != 1000)
        ExitProcess(449);

    if (!set_token || !set_token(NULL, NULL) || !revert() ||
        open_token(GetCurrentThread(), TOKEN_QUERY, TRUE, &rejected) ||
        GetLastError() != ERROR_NO_TOKEN || rejected ||
        !query_token(token, TokenType, &type, sizeof(type), &size) ||
        type != TokenImpersonation || !CloseHandle(token))
        ExitProcess(450);
}
