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
    CRYPT_PROVIDER_CERT cert={0};
    CRYPT_PROVIDER_SGNR signer={.csCertChain=1,.pasCertChain=&cert};
    CRYPT_PROVIDER_DATA data={.csSigners=1,.pasSigners=&signer};
    if (WTHelperProvDataFromStateData(&data)!=&data ||
        WTHelperGetProvSignerFromChain(&data,0,FALSE,0)!=&signer ||
        WTHelperGetProvSignerFromChain(&data,1,FALSE,0) ||
        WTHelperGetProvCertFromChain(&signer,0)!=&cert ||
        WTHelperGetProvCertFromChain(&signer,1)) ExitProcess(7);
    if (!HttpAddRequestHeadersW(request,L"X-Guest: first\r\n",-1,HTTP_ADDREQ_FLAG_ADD) ||
        HttpAddRequestHeadersW(request,L"x-guest: duplicate",-1,HTTP_ADDREQ_FLAG_ADD_IF_NEW) ||
        GetLastError()!=ERROR_HTTP_INVALID_HEADER ||
        !HttpAddRequestHeadersW(request,L"X-Guest: second",-1,HTTP_ADDREQ_FLAG_REPLACE)) ExitProcess(8);
    if (HttpSendRequestExW(request,NULL,NULL,0,0) || GetLastError()!=ERROR_INTERNET_DISCONNECTED ||
        InternetWriteFile(request,"a",1,&bytes) || bytes || GetLastError()!=ERROR_INTERNET_INCORRECT_HANDLE_STATE ||
        HttpEndRequestW(request,NULL,0,0) || GetLastError()!=ERROR_INTERNET_INCORRECT_HANDLE_STATE ||
        InternetQueryDataAvailable(request,&bytes,0,0) || bytes ||
        GetLastError()!=ERROR_INTERNET_INCORRECT_HANDLE_STATE) ExitProcess(9);
    if (InternetErrorDlg(NULL,request,ERROR_INTERNET_INVALID_CA,FLAGS_ERROR_UI_FLAGS_NO_UI,NULL)!=ERROR_CANCELLED ||
        InternetErrorDlg(NULL,request,ERROR_SUCCESS,0,NULL)!=ERROR_INVALID_HANDLE) ExitProcess(10);
    if (!InternetCloseHandle(session) || InternetCloseHandle(request) ||
        GetLastError()!=ERROR_INVALID_HANDLE || InternetCloseHandle(host)) ExitProcess(4);
    ExitProcess(42);
}
