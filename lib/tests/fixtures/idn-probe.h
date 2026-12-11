static BOOL idn_probe_equals(const WCHAR *left,const WCHAR *right)
{
    while (*left && *left==*right) { ++left; ++right; }
    return *left==*right;
}

static void check_idn(void)
{
    static const WCHAR unicode[]=L"bücher.example";
    static const WCHAR ascii[]=L"xn--bcher-kva.example";
    WCHAR result[64];
    if (IdnToAscii(0,unicode,-1,NULL,0)!=ARRAYSIZE(ascii) ||
        IdnToAscii(0,unicode,-1,result,ARRAYSIZE(result))!=ARRAYSIZE(ascii) ||
        !idn_probe_equals(result,ascii))
        ExitProcess(2091);
    if (IdnToUnicode(0,ascii,-1,NULL,0)!=ARRAYSIZE(unicode) ||
        IdnToUnicode(0,ascii,-1,result,ARRAYSIZE(result))!=ARRAYSIZE(unicode) ||
        !idn_probe_equals(result,unicode))
        ExitProcess(2092);
    if (IdnToNameprepUnicode(0,L"bücher。EXAMPLE",-1,result,ARRAYSIZE(result))!=ARRAYSIZE(unicode) ||
        !idn_probe_equals(result,unicode))
        ExitProcess(2093);
    result[ARRAYSIZE(ascii)-1]=L'!';
    if (IdnToAscii(0,unicode,ARRAYSIZE(unicode)-1,result,ARRAYSIZE(result))!=ARRAYSIZE(ascii)-1 ||
        result[ARRAYSIZE(ascii)-1]!=L'!')
        ExitProcess(2094);
    if (IdnToAscii(0,unicode,-1,result,1) || GetLastError()!=ERROR_INSUFFICIENT_BUFFER ||
        IdnToAscii(IDN_USE_STD3_ASCII_RULES,L"-example",-1,result,ARRAYSIZE(result)) ||
        GetLastError()!=ERROR_INVALID_NAME ||
        IdnToUnicode(0,L"xn--.example",-1,result,ARRAYSIZE(result)) || GetLastError()!=ERROR_INVALID_NAME)
        ExitProcess(2095);
    if (IdnToNameprepUnicode(IDN_USE_STD3_ASCII_RULES,L"example.",8,result,ARRAYSIZE(result))!=8 ||
        IdnToUnicode(IDN_USE_STD3_ASCII_RULES,L"example.",-1,result,ARRAYSIZE(result))!=9 ||
        !idn_probe_equals(result,L"example."))
        ExitProcess(2096);
}
