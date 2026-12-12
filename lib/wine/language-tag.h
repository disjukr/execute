static WCHAR language_lower(WCHAR ch)
{
    return ch>=L'A' && ch<=L'Z' ? ch+('a'-'A') : ch;
}

static BOOL tag_letter(WCHAR ch)
{
    ch=language_lower(ch);
    return ch>='a' && ch<='z';
}

/* Parse language, optional extlang/script/region, variants and extensions
 * without requiring the tag to be an installed Windows locale. */
static BOOL tag_parts(const WCHAR *s,UINT32 length,const WCHAR **script)
{
    UINT32 pos=0;
    unsigned extlangs=0,phase=0;
    BOOL private_use=FALSE,extension=FALSE,needs_part=FALSE;
    ULONGLONG singletons=0;
    if (!length) return FALSE;
    while (pos<length) {
        UINT32 start=pos;
        BOOL letters=TRUE,digits=TRUE;
        while (pos<length && s[pos]!='-') {
            BOOL letter=tag_letter(s[pos]),digit=s[pos]>='0' && s[pos]<='9';
            if (!letter && !digit) return FALSE;
            letters &= letter;
            digits &= digit;
            ++pos;
        }
        unsigned n=pos-start;
        if (!n || n>8 || (pos<length && ++pos==length)) return FALSE;
        WCHAR first=language_lower(s[start]);
        if (!start) {
            if (!letters) return FALSE;
            if (n==1) {
                if (first!='x') return FALSE;
                private_use=needs_part=TRUE;
            }
            if (n>3) phase=1;
        } else if (private_use) needs_part=FALSE;
        else if (n==1) {
            if (needs_part) return FALSE;
            unsigned bit=digits ? first-'0' : first-'a'+10;
            if (singletons & (1ull<<bit)) return FALSE;
            singletons|=1ull<<bit;
            private_use=first=='x';
            extension=needs_part=TRUE;
        } else if (extension) needs_part=FALSE;
        else if (!phase && n==3 && letters && extlangs<3) ++extlangs;
        else if (phase<2 && n==4 && letters) { *script=s+start; phase=2; }
        else if (phase<3 && ((n==2 && letters) || (n==3 && digits))) phase=3;
        else if (n>=5 || (n==4 && first>='0' && first<='9')) phase=4;
        else return FALSE;
    }
    return !needs_part;
}
