/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Pinned Wine kernelbase/file.c uses the signed NT timestamp range and
 * delegates the UTC fields to NTDLL. FILETIME itself is only DWORD-aligned. */
BOOL WINAPI FileTimeToSystemTime(const FILETIME *input,SYSTEMTIME *output)
{
    const DWORD low=input->dwLowDateTime, high=input->dwHighDateTime;
    if (high & 0x80000000u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const LARGE_INTEGER value={.LowPart=low,.HighPart=(LONG)high};
    guest_time_fields fields;
    RtlTimeToTimeFields(&value,&fields);
    *output=(SYSTEMTIME){
        .wYear=fields.year,.wMonth=fields.month,.wDayOfWeek=fields.weekday,
        .wDay=fields.day,.wHour=fields.hour,.wMinute=fields.minute,
        .wSecond=fields.second,.wMilliseconds=fields.milliseconds,
    };
    return TRUE;
}
