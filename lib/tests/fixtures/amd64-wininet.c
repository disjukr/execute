#include <windows.h>
#include <wininet.h>
#include <wintrust.h>

void start(void)
{
    if (WinVerifyTrust(NULL,NULL,NULL)!=E_INVALIDARG) ExitProcess(6);
    const char url[]="https://example.org:8443/docs?q=1";
    URL_COMPONENTSA parts={sizeof(parts)};
    parts.dwHostNameLength=parts.dwUrlPathLength=parts.dwExtraInfoLength=1;
    if (!InternetCrackUrlA(url,0,0,&parts) || parts.nScheme!=INTERNET_SCHEME_HTTPS ||
        parts.nPort!=8443 || parts.lpszHostName!=url+8 || parts.dwHostNameLength!=11 ||
        parts.lpszUrlPath!=url+24 || parts.dwUrlPathLength!=5 ||
        parts.lpszExtraInfo!=url+29 || parts.dwExtraInfoLength!=4) ExitProcess(5);
    DWORD_PTR value=0,context=0x123456789abcdef0ULL;
    DWORD bytes=sizeof(value);
    HINTERNET session=InternetOpenW(L"Execute",INTERNET_OPEN_TYPE_DIRECT,NULL,NULL,0);
    HINTERNET host=InternetConnectA(session,"example.invalid",80,NULL,NULL,INTERNET_SERVICE_HTTP,0,0);
    HINTERNET request=HttpOpenRequestA(host,"GET","/",NULL,NULL,NULL,0,context);
    if (!session || !host || !request) ExitProcess(1);
    if (!InternetQueryOptionW(request,INTERNET_OPTION_CONTEXT_VALUE,&value,&bytes) ||
        bytes!=sizeof(value) || value!=context) ExitProcess(2);
    if (HttpSendRequestW(request,NULL,0,NULL,0) || GetLastError()!=ERROR_INTERNET_DISCONNECTED)
        ExitProcess(3);
    if (!InternetCloseHandle(session) || InternetCloseHandle(request) ||
        GetLastError()!=ERROR_INVALID_HANDLE || InternetCloseHandle(host)) ExitProcess(4);
    ExitProcess(42);
}
