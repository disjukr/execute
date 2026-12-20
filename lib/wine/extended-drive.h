/* Recognize the Win32 extended DOS drive form. Device paths and UNC names
 * have their own roots and must never be resolved relative to the cwd. */
static inline BOOL extended_drive_path(const WCHAR *name)
{
    return name[0]=='\\' && name[1]=='\\' && name[2]=='?' && name[3]=='\\' &&
           (unsigned)((name[4]|32)-'a')<=25 && name[5]==':' && name[6]=='\\';
}
