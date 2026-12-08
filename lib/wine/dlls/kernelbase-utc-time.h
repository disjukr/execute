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
