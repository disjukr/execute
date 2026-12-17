static BOOL agile_same_guid(REFIID first,REFIID second)
{
    for (SIZE_T i=0;i<sizeof(*first);++i)
        if (((const BYTE *)first)[i]!=((const BYTE *)second)[i]) return FALSE;
    return TRUE;
}
