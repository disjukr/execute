static void check_user32_conversion(void)
{
    HMODULE mod=GetModuleHandleW(L"user32.dll");
#define USER_PROC(name) (void *)GetProcAddress(mod,#name)
    LPWSTR (WINAPI *lower)(LPWSTR)=USER_PROC(CharLowerW);
    DWORD (WINAPI *lower_n)(LPWSTR,DWORD)=USER_PROC(CharLowerBuffW);
    LPWSTR (WINAPI *upper)(LPWSTR)=USER_PROC(CharUpperW);
    DWORD (WINAPI *upper_n)(LPWSTR,DWORD)=USER_PROC(CharUpperBuffW);
    BOOL (WINAPI *encode)(LPCSTR,LPSTR)=USER_PROC(CharToOemA);
    BOOL (WINAPI *encode_n)(LPCSTR,LPSTR,DWORD)=USER_PROC(CharToOemBuffA);
    BOOL (WINAPI *encode_w)(LPCWSTR,LPSTR)=USER_PROC(CharToOemW);
    BOOL (WINAPI *encode_wn)(LPCWSTR,LPSTR,DWORD)=USER_PROC(CharToOemBuffW);
    BOOL (WINAPI *decode)(LPCSTR,LPSTR)=USER_PROC(OemToCharA);
    BOOL (WINAPI *decode_n)(LPCSTR,LPSTR,DWORD)=USER_PROC(OemToCharBuffA);
    BOOL (WINAPI *decode_w)(LPCSTR,LPWSTR)=USER_PROC(OemToCharW);
    BOOL (WINAPI *decode_wn)(LPCSTR,LPWSTR,DWORD)=USER_PROC(OemToCharBuffW);
#undef USER_PROC
    if (!lower || !lower_n || !upper || !upper_n || !encode || !encode_n ||
        !encode_w || !encode_wn || !decode || !decode_n || !decode_w || !decode_wn)
        ExitProcess(2740);

    WCHAR text[]={L'A',0,L'É',L'Z'};
    if (lower(text)!=text || text[0]!=L'a' || text[2]!=L'É' ||
        lower_n(text,3)!=3 || text[2]!=L'é' || text[3]!=L'Z' ||
        (ULONG_PTR)lower((LPWSTR)(ULONG_PTR)L'Ж')!=L'ж' ||
        upper(text)!=text || text[0]!=L'A' || upper_n(text,3)!=3 || text[2]!=L'É')
        ExitProcess(2741);

    /* All four regional builds have the same DBCS ANSI and OEM page. */
    WCHAR wide[6]={1,1,1,1,1,1};
    char bytes[9]={1,1,1,1,1,1,1,1,1}, ansi[6]={1,1,1,1,1,1};
    if (!encode_w(L"漢a",bytes) || !bytes[0] || !bytes[1] || bytes[2]!='a' ||
        bytes[3] || bytes[4]!=1 || !decode_w(bytes,wide) || wide[0]!=L'漢' ||
        wide[1]!=L'a' || wide[2] || wide[3]!=1) ExitProcess(2742);
    if (!encode(bytes,ansi) || !decode(ansi,ansi) || ansi[0]!=bytes[0] || ansi[1]!=bytes[1] ||
        ansi[2]!='a' || ansi[3] || ansi[4]!=1) ExitProcess(2743);

    SetLastError(514);
    ansi[1]=1;
    if (!encode_n(bytes,ansi,1) || !decode_n(ansi,ansi,1) || ansi[0]!=bytes[0] ||
        ansi[1]!=1 || GetLastError()!=514 || !decode_n(bytes,ansi,0) ||
        encode_w(NULL,bytes) || decode_n(NULL,ansi,2) || GetLastError()!=514)
        ExitProcess(2744);
    if (!encode_wn(L"漢",ansi,1) || ansi[0]!=bytes[0] || ansi[1]!=bytes[1] || ansi[2]!='a' ||
        !decode_wn("A\0B",wide,3) || wide[0]!=L'A' || wide[1] || wide[2]!=L'B' ||
        wide[3]!=1 || decode_wn(bytes,wide,0) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(2745);
}
