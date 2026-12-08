/* Pinned Wine kernelbase/file.c routes both clocks through NtQuerySystemTime;
 * GetSystemTime then uses the Wine NTDLL UTC calendar conversion. The NT
 * entry writes a FILETIME-sized value at an ordinary four-byte boundary. */
typedef struct {
    SHORT year,month,day,hour,minute,second,milliseconds,weekday;
} guest_time_fields;
_Static_assert(sizeof(guest_time_fields)==16,"Wine TIME_FIELDS ABI");
_Static_assert(sizeof(FILETIME)==sizeof(LARGE_INTEGER),"FILETIME and NT timestamp ABI");

__declspec(dllimport) NTSTATUS WINAPI NtQuerySystemTime(LARGE_INTEGER *);
__declspec(dllimport) void WINAPI RtlTimeToTimeFields(const LARGE_INTEGER *,guest_time_fields *);

void WINAPI GetSystemTimeAsFileTime(FILETIME *output)
{
    NtQuerySystemTime((LARGE_INTEGER *)output);
}

void WINAPI GetSystemTime(SYSTEMTIME *output)
{
    LARGE_INTEGER utc;
    if (NtQuerySystemTime(&utc)) return;
    guest_time_fields fields;
    RtlTimeToTimeFields(&utc,&fields);
    *output=(SYSTEMTIME){
        .wYear=fields.year,.wMonth=fields.month,.wDay=fields.day,.wDayOfWeek=fields.weekday,
        .wHour=fields.hour,.wMinute=fields.minute,.wSecond=fields.second,.wMilliseconds=fields.milliseconds,
    };
}

/* Follow pinned Wine kernelbase/file.c for the Win32 conversion and error.
 * Apply the documented unsigned SYSTEMTIME year range before narrowing to
 * Wine's signed TIME_FIELDS, whose arithmetic assumes a bounded year. */
__declspec(dllimport) BOOLEAN WINAPI RtlTimeFieldsToTime(guest_time_fields *, LARGE_INTEGER *);

BOOL WINAPI SystemTimeToFileTime(const SYSTEMTIME *system,FILETIME *output)
{
    LARGE_INTEGER value;
    const WORD year=system->wYear;
    const BOOL leap=year%4==0 && (year%100!=0 || year%400==0);
    /* Unlike Win32, the pinned RTL indexes the leap table for every February.
     * Reject only the extra non-leap day here; RTL validates all other fields. */
    if (year >= 1601 && year <= 30827 &&
        (system->wMonth!=2 || system->wDay!=29 || leap)) {
        guest_time_fields fields={
            .year=system->wYear, .month=system->wMonth, .day=system->wDay,
            .hour=system->wHour, .minute=system->wMinute, .second=system->wSecond,
            .milliseconds=system->wMilliseconds,
        };
        if (RtlTimeFieldsToTime(&fields,&value)) {
            *output=(FILETIME){value.LowPart,(DWORD)value.HighPart};
            return TRUE;
        }
    }
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}
