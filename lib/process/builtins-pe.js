import { readFileSync, writeFileSync } from "node:fs";
import {buildKernel32Fls, flsExports, flsGuestSymbols} from "../wine/kernel32/fls-build.js";
import {buildKernel32PseudoHandles, pseudoHandleExports} from "../wine/kernel32/pseudo-handles-build.js";
import {buildKernel32StartupInfo, tebFunctions, startupInfoExports, startupInfoGuestSymbols} from "../wine/kernel32/startup-info-build.js";
import { join } from "node:path";
import { runCommand, indexOf } from "../build-tools.js";
import { buildUserPfn, userPfnExports, genericTableExports } from "../wine/ntdll/user-pfn-build.js";
import { buildWinePolicy } from "../wine/ntdll/license-build.js";
import { buildResources, resourceExports } from "../wine/ntdll/resource-build.js";
import { buildAlpcAttributes, alpcAttributeExports } from "../wine/ntdll/alpc-build.js";
import { rtlGuestExports } from "../wine/ntdll/guest-build.js";
import { buildNtdllTeb, ntdllTebFunctions } from "../wine/ntdll/teb-build.js";
import { buildStackWalk, stackWalkExports } from "../wine/ntdll/stack-walk-build.js";
import {buildNativeLibrary, nativeLibraryExports} from "../wine/ntdll/native-library-build.js";
import { buildUnwindHandlers } from "../wine/ntdll/unwind-handlers-build.js";
import { buildCaptureContext, captureContextExports } from "../wine/ntdll/capture-context-build.js";
import { buildVersion, versionExports } from "../wine/ntdll/version-build.js";
import { buildDebugPrint, debugPrintExports } from "../wine/ntdll/debug-print-build.js";
import {buildSoftwareRaise,softwareRaiseExports,linkedExceptionRva} from "../wine/ntdll/software-raise-build.js";
import { vectoredExports } from "../wine/ntdll/vectored-build.js";
// Build PE export thunks for guest calls into the Wasm core.

// Keep newly appended gates at the end of the established combined table.
const trailingNtdllServices = {
  NtQuerySystemTime: "NT_QUERY_SYSTEM_TIME",
  ZwQuerySystemTime: "NT_QUERY_SYSTEM_TIME",
};
const addedNtdllServices = {
  NtQueryPerformanceCounter: "NT_QUERY_PERFORMANCE_COUNTER",
  NtCreateEvent: "NT_CREATE_EVENT",
  NtSetEvent: "NT_SET_EVENT",
  NtResetEvent: "NT_RESET_EVENT",
  NtPulseEvent: "NT_PULSE_EVENT",
  NtCreateMutant: "NT_CREATE_MUTANT",
  NtReleaseMutant: "NT_RELEASE_MUTANT",
  NtOpenSemaphore: "NT_OPEN_SEMAPHORE",
  NtCreateSemaphore: "NT_CREATE_SEMAPHORE",
  NtReleaseSemaphore: "NT_RELEASE_SEMAPHORE",
  NtOpenDirectoryObject: "NT_OPEN_DIRECTORY",
  NtCreateSection: "NT_CREATE_SECTION",
  NtMapViewOfSection: "NT_MAP_SECTION",
  NtUnmapViewOfSection: "NT_UNMAP_SECTION",
  RtlEncodePointer: "RTL_ENCODE_POINTER",
  RtlDecodePointer: "RTL_DECODE_POINTER",
  RtlQueryPerformanceCounter: "RTL_QUERY_PERFORMANCE_COUNTER",
  RtlQueryPerformanceFrequency: "RTL_QUERY_PERFORMANCE_FREQUENCY",
};

const kernelbaseForwardNames = (
  "CopyFileExW " +
  "GetConsoleInputExeNameA GetConsoleInputExeNameW SetConsoleInputExeNameA SetConsoleInputExeNameW " +
  "GetTempPath2W InitializeConditionVariable " +
  "EnumSystemLocalesEx EnumCalendarInfoExEx EnumTimeFormatsEx GetCalendarInfoEx GetDateFormatEx GetTimeFormatEx " +
  "GetConsoleCursorInfo SetConsoleCursorInfo GetConsoleScreenBufferInfoEx SetConsoleOutputCP SetConsoleCP ReadConsoleOutputW WriteConsoleOutputW " +
  "CreateTimerQueue ChangeTimerQueueTimer DeleteTimerQueueEx DeleteTimerQueue " +
  "GetComputerNameA GetComputerNameExA TerminateThread GetDriveTypeA IsNormalizedString FileTimeToDosDateTime " +
  "OpenFileMappingA GetLargePageMinimum GetNumaNodeProcessorMask GetLogicalDriveStringsW OpenMutexW " +
  "LCMapStringA lstrcpynW lstrcpynA SetFileCompletionNotificationModes " +
  "GetCurrentConsoleFontEx GetCurrentConsoleFont SetCurrentConsoleFontEx GetConsoleFontSize " +
  "GetComputerNameW GetComputerNameExW RegisterWaitForSingleObjectEx GetVersionExA CompareStringA " +
  "CreateMutexExA " +
  "CreateMutexA FindResourceExA GetDateFormatA GetTimeFormatA " +
  "GetFileVersionInfoByHandle " +
  "WerSetFlags WerGetFlags " +
  "K32EnumProcesses K32EnumProcessModulesEx K32EnumProcessModules K32GetModuleBaseNameW K32GetModuleBaseNameA " +
  "SetWaitableTimerEx " +
  "GetLocaleInfoA VerLanguageNameA VerLanguageNameW " +
  "GetThreadErrorMode SetThreadErrorMode GetCurrentActCtx AddRefActCtx " +
  "WerRegisterRuntimeExceptionModule WerUnregisterRuntimeExceptionModule " +
  "GetNumberOfConsoleInputEvents ReadConsoleInputExA ReadConsoleInputExW ReadConsoleInputA ReadConsoleInputW PeekConsoleInputA PeekConsoleInputW Beep SystemTimeToTzSpecificLocalTime " +
  "GetLogicalDrives " +
  "LockFileEx UnlockFileEx " +
  "QueueUserAPC " +
  "InitializeContext2 InitializeContext CopyContext SetXStateFeaturesMask GetXStateFeaturesMask " +
  "GetPrivateProfileSectionNamesW GetPrivateProfileStringW GetPrivateProfileIntW GetPrivateProfileSectionW WritePrivateProfileStringW " +
  "CreateIoCompletionPort PostQueuedCompletionStatus GetQueuedCompletionStatus GetQueuedCompletionStatusEx " +
  "CreateNamedPipeW ConnectNamedPipe DisconnectNamedPipe SetNamedPipeHandleState TransactNamedPipe CancelIo " +
  "VirtualLock VirtualUnlock FlushViewOfFile " +
  "GetNLSVersionEx GetCalendarInfoW EnumCalendarInfoExW EnumTimeFormatsW " +
  "IsProcessInJob QueryInformationJobObject GetDiskFreeSpaceW GetDiskFreeSpaceA GetWindowsDirectoryA LocalFileTimeToFileTime DosDateTimeToFileTime TzSpecificLocalTimeToSystemTime GetUserDefaultLangID " +
  "AllocConsole FreeConsole " +
  "SetThreadGroupAffinity SetThreadIdealProcessor IsThreadAFiber SetThreadAffinityMask " +
  "ConvertFiberToThread ConvertThreadToFiber ConvertThreadToFiberEx CreateFiber CreateFiberEx DeleteFiber SwitchToFiber " +
  "CompareFileTime CreateMemoryResourceNotification SetConsoleCtrlHandler AddVectoredExceptionHandler RemoveVectoredExceptionHandler " +
  "AddVectoredContinueHandler RemoveVectoredContinueHandler " +
  "ReleaseActCtx FindFirstFileExA FindFirstFileA FindNextFileA " +
  "GetLogicalProcessorInformation GetNumaHighestNodeNumber FreeLibraryAndExitThread " +
  "CreateSemaphoreW SetThreadStackGuarantee IsDBCSLeadByteEx IsDBCSLeadByte " +
  "Heap32ListFirst Heap32ListNext Heap32First Heap32Next " +
  "CreateToolhelp32Snapshot Process32FirstW Process32NextW Process32First Process32Next Thread32First Thread32Next Module32FirstW Module32NextW Module32First Module32Next " +
  "IsValidLocale SetThreadUILanguage SetThreadPreferredUILanguages " +
  "ExpandEnvironmentStringsA EnumSystemLocalesW EnumResourceTypesW EnumResourceNamesW EnumResourceTypesExW EnumResourceNamesExW GlobalMemoryStatus " +
  "GetTimeZoneInformation QueryDosDeviceW QueryFullProcessImageNameW QueryFullProcessImageNameA GetOsManufacturingMode " +
  "GetConsoleCP ReadConsoleW SetConsoleMode SetConsoleCursorPosition ScrollConsoleScreenBufferW FillConsoleOutputAttribute FlushConsoleInputBuffer FillConsoleOutputCharacterW SetConsoleTitleW GetConsoleTitleW GetConsoleDisplayMode GetConsoleWindow MoveFileWithProgressW SetLocalTime " +
  "GetVersion FileTimeToLocalFileTime NeedCurrentDirectoryForExePathW GetThreadGroupAffinity GetNumaNodeProcessorMaskEx " +
  "GetVolumeInformationA GetVolumeInformationW GetVolumeInformationByHandleW GetVolumePathNameW " +
  "GetProcessShutdownParameters SetProcessShutdownParameters " +
  "ActivateActCtx AreFileApisANSI CreateActCtxW CreateEventExW CreateEventW CreateFileMappingW " +
  "CreateMutexExW CreateSemaphoreExW DeactivateActCtx DisableThreadLibraryCalls DuplicateHandle FileTimeToSystemTime " +
  "FindActCtxSectionStringW FindResourceExW FindStringOrdinal GetErrorMode GetModuleFileNameA GetModuleHandleExA GetModuleHandleExW GetStdHandle " +
  "GetStringTypeExW GetStringTypeW GetTickCount GetTickCount64 CreatePipe SetHandleInformation QueryUnbiasedInterruptTime GetWindowsDirectoryW HeapCompact " +
  "HeapQueryInformation HeapWalk InitializeCriticalSectionAndSpinCount InitializeCriticalSectionEx " +
  "InitOnceBeginInitialize InitOnceComplete InitOnceExecuteOnce " +
  "IsDebuggerPresent LoadLibraryExA LocalLock LocalUnlock MapViewOfFile OpenSemaphoreW " +
  "QueryActCtxW ReleaseMutex ReleaseSemaphore ResetEvent SetEnvironmentVariableW SetErrorMode SetEvent " +
  "SetStdHandle SleepConditionVariableSRW SystemTimeToFileTime UnmapViewOfFile VerifyVersionInfoW VirtualProtect " +
  "IsProcessorFeaturePresent LocalSize LocalReAlloc OpenProcessToken GetTokenInformation lstrcmpiW " +
  "GetFileAttributesW SetEndOfFile SetFilePointerEx SetFilePointer GetSystemInfo GetNativeSystemInfo " +
  "K32GetModuleFileNameExW GetUserDefaultUILanguage GetLocaleInfoW GetLocalTime " +
  "AddAtomW FindAtomW DeleteAtom GlobalAddAtomW GlobalFindAtomW GlobalDeleteAtom " +
  "GetDateFormatW GetTimeFormatW FindNLSString SetCurrentDirectoryW FormatMessageW GetFileAttributesExW CreateDirectoryW HeapSetInformation " +
  "LocaleNameToLCID GetLocaleInfoEx FormatMessageA GetCurrentPackageFullName GetCurrentApplicationUserModelId " +
  "ParseApplicationUserModelId GetProcessMitigationPolicy GetSystemDEPPolicy GetProcessDEPPolicy SetProcessDEPPolicy " +
  "CreateThreadpoolTimer SetThreadpoolTimer WaitForThreadpoolTimerCallbacks CloseThreadpoolTimer SetThreadpoolTimerEx " +
  "RegisterApplicationRestart GetApplicationRestartSettings UnregisterApplicationRestart " +
  "FreeLibrary OutputDebugStringW DebugBreak DeleteFileW GetFileInformationByHandle " +
  "FindFirstFileW FindNextFileW FindFirstStreamW FindNextStreamW FindClose GetDiskFreeSpaceExW " +
  "FindFirstFileExW GetLongPathNameW GetShortPathNameW GetFileInformationByHandleEx Sleep OpenProcess GetProcessId VirtualQuery SetFileInformationByHandle " +
  "TrySubmitThreadpoolCallback CreateThreadpoolWait SetThreadpoolWait SetThreadpoolWaitEx WaitForThreadpoolWaitCallbacks CloseThreadpoolWait " +
  "VirtualAlloc VirtualFree GetCPInfo GetOEMCP IsValidCodePage OpenEventW CopyFileW GetPackagePathByFullName GetCurrentPackagePath " +
  "MoveFileExW RemoveDirectoryW DeviceIoControl GetFileType FlushFileBuffers GetTempPathW " +
  "GetTempPathA GetTempFileNameA CreateDirectoryA DeleteFileA GetFileAttributesA GetFileAttributesExA SetFileAttributesA GetDiskFreeSpaceExA " +
  "MoveFileExA SetEnvironmentVariableA " +
  "CreateSymbolicLinkW GetCommandLineA CreateThreadpoolWork SubmitThreadpoolWork WaitForThreadpoolWorkCallbacks " +
  "CloseThreadpoolWork CallbackMayRunLong FreeLibraryWhenCallbackReturns WaitForMultipleObjects WaitForMultipleObjectsEx GetThreadId " +
  "CompareStringEx ResolveLocaleName LCMapStringW LCMapStringEx OpenThread GetThreadPriority SetThreadPriority GetHandleInformation " +
  "CreateWaitableTimerExW SetWaitableTimer CancelWaitableTimer " +
  "SetProcessPreferredUILanguages GetProcessPreferredUILanguages GetSystemPreferredUILanguages " +
  "GetUserPreferredUILanguages GetUserDefaultLocaleName " +
  "SwitchToThread RaiseFailFastException " +
  "PackageFamilyNameFromFullName PackageIdFromFullName GetCurrentPackageFamilyName " +
  "GetConsoleMode GetConsoleOutputCP WriteConsoleW DelayLoadFailureHook " +
  "GetFileSize GetFileSizeEx GetFileTime GetTempFileNameW " +
  "GetVersionExW InitOnceInitialize OutputDebugStringA IsWow64Process IsWow64Process2 " +
  "Wow64DisableWow64FsRedirection Wow64RevertWow64FsRedirection AddDllDirectory RemoveDllDirectory SetDefaultDllDirectories " +
  "AppPolicyGetWindowingModel " +
  "AppPolicyGetThreadInitializationType AppPolicyGetProcessTerminationMethod " +
  "AppPolicyGetMediaFoundationCodecLoading AppPolicyGetShowDeveloperDiagnostic " +
  "UnmapViewOfFileEx " +
  "GetThreadUILanguage GetSystemDefaultUILanguage GetUserDefaultLCID LCIDToLocaleName " +
  "GetCurrentPackageInfo GetCurrentPackageId GetPackagesByPackageFamily " +
  "GetSystemWindowsDirectoryW GetSystemDirectoryW K32GetModuleInformation " +
  "GetSystemWow64DirectoryW GetSystemWow64DirectoryA " +
  "GetFinalPathNameByHandleA GetFinalPathNameByHandleW GetDriveTypeW GetThreadPreferredUILanguages " +
  "CreateMutexW GetProcessAffinityMask SearchPathW GetCurrentPackageInfo2 " +
  "CreateThreadpoolCleanupGroup CloseThreadpoolCleanupGroupMembers CloseThreadpoolCleanupGroup " +
  "GetDynamicTimeZoneInformation GetThreadTimes " +
  "PowerCreateRequest PowerSetRequest PowerClearRequest OpenThreadToken RevertToSelf " +
  "GetPriorityClass SetPriorityClass FindNLSStringEx K32GetProcessMemoryInfo OfferVirtualMemory ReclaimVirtualMemory " +
  "GetProcessWorkingSetSize GetProcessWorkingSetSizeEx SetProcessWorkingSetSize SetProcessWorkingSetSizeEx " +
  "OpenFileMappingW IdnToAscii IdnToUnicode IdnToNameprepUnicode SignalObjectAndWait GlobalHandle " +
  "SetFileTime SetFileAttributesW CopyFile2 GetSystemTimePreciseAsFileTime CreateHardLinkW " +
  "SleepEx SleepConditionVariableCS CreateEventA CreateEventExA GetWriteWatch ResetWriteWatch TerminateProcessOnMemoryExhaustion " +
  "WerRegisterMemoryBlock WerUnregisterMemoryBlock SetThreadDescription GetThreadDescription ProcessIdToSessionId " +
  "InitializeProcThreadAttributeList UpdateProcThreadAttribute DeleteProcThreadAttributeList GetProcessTimes " +
  "GetSystemDirectoryA K32GetModuleFileNameExA " +
  "VirtualProtectEx VirtualAllocEx VirtualFreeEx VirtualQueryEx FlushInstructionCache GetEnabledXStateFeatures " +
  "CreateProcessA CancelIoEx GetOverlappedResult WaitNamedPipeW PeekNamedPipe SetThreadInformation GetThreadInformation " +
  "GetConsoleScreenBufferInfo SetConsoleTextAttribute ReadProcessMemory WriteProcessMemory SetProcessValidCallTargets " +
  "lstrcmpA lstrcmpW CreateWaitableTimerW GetEnvironmentVariableA GlobalMemoryStatusEx " +
  "GlobalAddAtomA GetSystemPowerStatus SetDllDirectoryA SetDllDirectoryW GetDllDirectoryA GetDllDirectoryW GetCurrentDirectoryA " +
  "VerifyVersionInfoA CreateWaitableTimerExA CreateWaitableTimerA " +
  "HeapDestroy CreateFile2 GetFullPathNameA MapViewOfFileEx CreateFileMappingA lstrcmpiA SetThreadToken " +
  "GetThreadContext SetThreadContext GlobalReAlloc PulseEvent GetSystemDefaultLCID " +
  "FindFirstChangeNotificationW FindNextChangeNotification FindCloseChangeNotification ReadDirectoryChangesW GetSystemDefaultLangID " +
  "GetThreadLocale CompareStringW FindAtomA GlobalFlags GetPackageFullName GetPackageFamilyName QueueUserWorkItem " +
  "SetThreadLocale OpenEventA NormalizeString MoveFileW LockFile UnlockFile CreateTimerQueueTimer DeleteTimerQueueTimer " +
  "GetProductInfo HeapLock HeapUnlock GetCurrentThreadStackLimits GetLogicalProcessorInformationEx " +
  "GetActiveProcessorGroupCount GetActiveProcessorCount GetMaximumProcessorGroupCount " +
  "GetMaximumProcessorCount " +
  "PrefetchVirtualMemory DiscardVirtualMemory " +
  "ReplaceFileW " +
  "AttachConsole FoldStringW GetGeoInfoW GetUserGeoID GetVolumeNameForVolumeMountPointW " +
  "GetVolumePathNamesForVolumeNameW FindFirstVolumeA FindNextVolumeA FindFirstVolumeW FindNextVolumeW FindVolumeClose " +
  "K32GetMappedFileNameW " +
  "QueryInterruptTimePrecise QueryUnbiasedInterruptTimePrecise " +
  "CreateJobObjectW CreateJobObjectA OpenJobObjectW OpenJobObjectA SetInformationJobObject " +
  "AssignProcessToJobObject TerminateJobObject " +
  "GetProcessHandleCount " +
  "SetProcessMitigationPolicy " +
  "CreateSemaphoreA CreateSemaphoreExA OpenSemaphoreA OpenMutexA GetProcessInformation " +
  "SetProcessInformation " +
  "GetNamedPipeInfo GetNamedPipeClientProcessId GetNamedPipeServerProcessId " +
  "CheckRemoteDebuggerPresent " +
  "K32GetPerformanceInfo " +
  "K32QueryWorkingSetEx " +
  "EnumSystemFirmwareTables GetSystemFirmwareTable " +
  "GetThreadPriorityBoost SetThreadPriorityBoost GetFirmwareType WTSGetActiveConsoleSessionId " +
  "GetNumberFormatW GetNumberFormatEx GetCurrencyFormatW GetCurrencyFormatEx " +
  "QueryThreadCycleTime QueryProcessCycleTime SetThreadExecutionState RegisterWaitForSingleObject UnregisterWait UnregisterWaitEx " +
  "IsValidLanguageGroup EnumSystemCodePagesW " +
  "CreateNamedPipeA WaitNamedPipeA"
).split(" ");
const ntdllForwardNames = {
  SetCriticalSectionSpinCount: "RtlSetCriticalSectionSpinCount",
  AcquireSRWLockExclusive: "RtlAcquireSRWLockExclusive",
  AcquireSRWLockShared: "RtlAcquireSRWLockShared",
  DecodePointer: "RtlDecodePointer",
  DeleteCriticalSection: "RtlDeleteCriticalSection",
  EncodePointer: "RtlEncodePointer",
  GetProcessHeaps: "RtlGetProcessHeaps",
  GetCurrentProcessorNumber: "NtGetCurrentProcessorNumber",
  FlushProcessWriteBuffers: "NtFlushProcessWriteBuffers",
  InitializeCriticalSection: "RtlInitializeCriticalSection",
  InitializeSListHead: "RtlInitializeSListHead",
  InitializeSRWLock: "RtlInitializeSRWLock",
  InterlockedPopEntrySList: "RtlInterlockedPopEntrySList",
  QueryDepthSList: "RtlQueryDepthSList",
  InterlockedFlushSList: "RtlInterlockedFlushSList",
  InterlockedPushEntrySList: "RtlInterlockedPushEntrySList",
  QueryPerformanceCounter: "RtlQueryPerformanceCounter",
  QueryPerformanceFrequency: "RtlQueryPerformanceFrequency",
  ReleaseSRWLockExclusive: "RtlReleaseSRWLockExclusive",
  ReleaseSRWLockShared: "RtlReleaseSRWLockShared",
  RestoreLastError: "RtlRestoreLastWin32Error",
  RtlCaptureStackBackTrace: "RtlCaptureStackBackTrace",
  RtlCompareMemory: "RtlCompareMemory",
  RtlCopyMemory: "RtlCopyMemory",
  RtlFillMemory: "RtlFillMemory",
  RtlMoveMemory: "RtlMoveMemory",
  RtlPcToFileHeader: "RtlPcToFileHeader",
  RtlRaiseException: "RtlRaiseException",
  RtlRestoreContext: "RtlRestoreContext",
  RtlUnwind: "RtlUnwind",
  RtlUnwindEx: "RtlUnwindEx",
  RtlZeroMemory: "RtlZeroMemory",
  TryAcquireSRWLockExclusive: "RtlTryAcquireSRWLockExclusive",
  TryAcquireSRWLockShared: "RtlTryAcquireSRWLockShared",
  TryEnterCriticalSection: "RtlTryEnterCriticalSection",
  WakeAllConditionVariable: "RtlWakeAllConditionVariable",
  WakeConditionVariable: "RtlWakeConditionVariable",
};

const msvcrtUcrtNames = (
  "_errno _ui64tow_s _ultow_s _wcslwr _wcslwr_s iswascii iswcntrl iswpunct _wtoi _wtol bsearch isalpha " +
  "isspace iswalnum iswdigit iswxdigit isxdigit rand_s strncmp strnlen " +
  "towlower wcscat_s wcscpy_s wcsncat_s wcsncpy_s wcsnlen wcsrchr wcsstr " +
  "wcstok_s wcstoul _wfopen fclose fread fwrite ferror feof fgets __uncaught_exception " +
  "__setusermatherr __wgetmainargs _wcmdln _fmode _commode _exit exit _cexit " +
  "__C_specific_handler __CxxFrameHandler3 __CxxFrameHandler4 _aligned_free _aligned_malloc _aligned_realloc " +
  "_callnewh _CxxThrowException _finite _initterm _isnan _itow_s _purecall _wcsicmp _wcsnicmp " +
  "acosf atan atan2f ceil ceilf cos cosf expf floor floorf fmodf free iswspace log logf malloc memcmp memcpy " +
  "memmove memset modff powf realloc sin sinf sqrt sqrtf strcmp strstr tanf tolower wcschr wcscmp wcsncmp wcstod wcstol" +
  " __dllonexit _onexit _lock _unlock memcpy_s memmove_s iswalpha _vsnprintf _vsnwprintf _snprintf_s swscanf_s" +
  " rand srand atol towupper _stricmp qsort_s qsort isdigit strtol _wtoi64 _wcstoui64" +
  " _ltoa _ltoa_s _itoa_s _itow _ui64tow _i64tow_s _memicmp _snwprintf_s swprintf_s _snwscanf_s" +
  " ___lc_codepage_func ___mb_cur_max_func _beginthreadex _clearfp _hypot _strnicmp _ultoa _wcsdup" +
  " abort acos asin atoi calloc cosh exp fflush fgetc fgetwc fputc fputs fputwc frexp fseek isalnum" +
  " islower isupper localeconv mbstowcs_s memchr pow setlocale signal strcat strcpy strcspn strerror" +
  " strlen strncpy strrchr strtoul tan tanh toupper ungetc wcslen wcsspn wcstombs wcstombs_s" +
  " __getmainargs __initenv _acmdln _tzset _timezone _daylight _tzname _gmtime64 _time64 strftime wcsftime" +
  " _endthreadex _filelengthi64 _fileno _fstat64 _get_osfhandle _getmaxstdio _getpid _lseeki64 _putenv_s" +
  " _read _setmaxstdio fopen_s strcpy_s _wchdir _wfsopen _wgetcwd fgetpos fsetpos getenv iswctype log10" +
  " longjmp mbstowcs putc remove rewind setvbuf strncat ungetwc wcscpy _strtoui64 _strtoi64 _open _close" +
  " _vscprintf _vsnprintf_s printf"
).split(" ");

// Match the service names in core.c. The PE linker handles Win32 forwarders.
export const services = {
  msvcrt: {
    _cputs: "CPUTS",
    strchr: "STRCHR",
    __threadhandle: "kernel32.GetCurrentThread",
    __threadid: "kernel32.GetCurrentThreadId",
    ...Object.fromEntries(msvcrtUcrtNames.map(name => [name, "ucrtbase." + name])),
    __set_app_type: "ucrtbase._set_app_type",
    __iob_func: "ucrtbase.__iob_func",
    fopen: "ucrtbase.fopen",
    fprintf: "ucrtbase.fprintf",
    vfprintf: "ucrtbase.vfprintf",
    _write: "ucrtbase._write",
    sscanf: "ucrtbase.sscanf",
    sscanf_s: "ucrtbase.sscanf_s",
    _vscwprintf: "ucrtbase._vscwprintf",
    _vsnwprintf_s: "ucrtbase._vsnwprintf_s",
    mbtowc: "ucrtbase.mbtowc",
    strpbrk: "ucrtbase.strpbrk",
    __lconv_init: "ucrtbase.__initialize_lconv_for_unsigned_char",
    "?_set_new_mode@@YAHH@Z": "ucrtbase._set_new_mode",
    "?_set_new_handler@@YAP6AH_K@ZP6AH0@Z@Z": "ucrtbase._set_new_handler",
    _fpclass: "ucrtbase._o__fpclass",
    _ismbblead: "ucrtbase._ismbblead",
    _strdup: "ucrtbase._o__strdup",
    _wfopen_s: "ucrtbase._o__wfopen_s",
    atof: "ucrtbase._o_atof",
    ftell: "ucrtbase._o_ftell",
    getc: "ucrtbase.fgetc",
    getwc: "ucrtbase.fgetwc",
    putwc: "ucrtbase.fputwc",
    _setjmp: "ucrtbase.__intrinsic_setjmp",
    sinh: "ucrtbase._o_sinh",
    strcat_s: "ucrtbase._o_strcat_s",
    _XcptFilter: "ucrtbase._seh_filter_exe",
    "?terminate@@YAXXZ": "ucrtbase.terminate",
    time: "ucrtbase._time64",
    "??0exception@@QEAA@AEBQEBD@Z": "ucrtbase.wine_legacy_exception_ctor",
    "??0exception@@QEAA@AEBQEBDH@Z": "ucrtbase.wine_legacy_exception_ctor_noalloc",
    "??0exception@@QEAA@AEBV0@@Z": "ucrtbase.wine_legacy_exception_copy_ctor",
    "??1exception@@UEAA@XZ": "ucrtbase.wine_legacy_exception_dtor",
    "?what@exception@@UEBAPEBDXZ": "ucrtbase.wine_legacy_exception_what",
    "??1type_info@@UEAA@XZ": "ucrtbase.wine_legacy_type_info_dtor",
    "_amsg_exit": "ucrtbase._amsg_exit",
    "??3@YAXPEAX@Z": "ucrtbase.free",
    "??_V@YAXPEAX@Z": "ucrtbase.free",
    "??0exception@@QEAA@XZ": "ucrtbase.wine_legacy_exception_default_ctor",
    "wcscspn": "ucrtbase.wcscspn",
    "atan2": "ucrtbase.atan2",
    "fmod": "ucrtbase.fmod",
  },
  kernel32: {
    ...Object.fromEntries(
      [
        "FindResourceA",
        "FindResourceW",
        "LoadResource",
        "LockResource",
        "SizeofResource",
        "FreeResource",
        "GetACP",
        "GetCurrentDirectoryW",
        "GetSystemTime",
        "GetSystemTimeAsFileTime",
        "SetUnhandledExceptionFilter",
        "UnhandledExceptionFilter",
        "RaiseException",
        "LocalAlloc",
        "LocalFree",
        "GlobalAlloc",
        "GlobalFree",
        "GlobalLock",
        "GlobalUnlock",
        "GlobalSize",
        "WideCharToMultiByte",
        "MultiByteToWideChar",
      ].map((name) => [name, "kernelbase." + name]),
    ),
    CreateThread: "CREATE_THREAD",
    CreateRemoteThread: "CREATE_SELF_THREAD",
    CreateRemoteThreadEx: "CREATE_SELF_THREAD_EX",
    ExitThread: "EXIT_THREAD",
    GetExitCodeThread: "GET_THREAD_CODE",
    CreateProcessW: "CREATE_PROCESS",
    CreateProcessAsUserW: "CREATE_PROCESS_AS_USER",
    ResumeThread: "RESUME_THREAD",
    SuspendThread: "SUSPEND_THREAD",
    GetCurrentProcessId: "CURRENT_PID",
    GetCurrentThreadId: "CURRENT_TID",
    GetExitCodeProcess: "GET_EXIT_CODE",
    WaitForSingleObject: "WAIT_SINGLE",
    CreateFileA: "OPEN_FILE_A",
    CreateFileW: "OPEN_FILE_W",
    WriteFile: "WRITE_FILE",
    ReadFile: "READ_FILE",
    CloseHandle: "CLOSE_HANDLE",
    GetLastError: "LAST_ERROR",
    SetLastError: "RTL_SET_LAST_ERROR",
    GetModuleFileNameW: "MODULE_FILENAME_W",
    GetModuleHandleA: "MODULE_HANDLE_A",
    GetModuleHandleW: "MODULE_HANDLE_W",
    TlsAlloc: "TLS_ALLOC",
    TlsFree: "TLS_FREE",
    TlsGetValue: "TLS_GET",
    TlsSetValue: "TLS_SET",
    LoadLibraryA: "LOAD_LIBRARY_A",
    LoadLibraryW: "LOAD_LIBRARY_W",
    GetProcAddress: "GET_PROC_ADDRESS",
    ResolveDelayLoadedAPI: "ntdll.LdrResolveDelayLoadedAPI",
    ExitProcess: "EXIT_PROCESS",
    TerminateProcess: "TERMINATE_GUEST_PROCESS",
    IsBadReadPtr: "BAD_READ_PTR",
    IsBadWritePtr: "BAD_WRITE_PTR",
    IsBadCodePtr: "BAD_CODE_PTR",
    MulDiv: "kernelbase.MulDiv",
    CompareStringOrdinal: "kernelbase.CompareStringOrdinal",
    GetFullPathNameW: "kernelbase.GetFullPathNameW",
    LoadLibraryExW: "kernelbase.LoadLibraryExW",
    RtlCaptureContext: "ntdll.RtlCaptureContext",
    RtlLookupFunctionEntry: "ntdll.RtlLookupFunctionEntry",
    RtlAddFunctionTable: "ntdll.RtlAddFunctionTable",
    RtlDeleteFunctionTable: "ntdll.RtlDeleteFunctionTable",
    RtlInstallFunctionTableCallback: "ntdll.RtlInstallFunctionTableCallback",
    RtlVirtualUnwind: "ntdll.RtlVirtualUnwind",
    VerSetConditionMask: "kernelbase.VerSetConditionMask",
    GetCommandLineW: "GET_CMDLINE",
    GetEnvironmentVariableW: "GET_ENVIRONMENT_VARIABLE_W",
    lstrlen: "LSTRLEN_A",
    lstrlenA: "LSTRLEN_A",
    lstrlenW: "LSTRLEN_W",
    lstrcpy: "LSTRCPY_A", lstrcpyA: "LSTRCPY_A", lstrcpyW: "LSTRCPY_W",
    lstrcat: "LSTRCAT_A", lstrcatA: "LSTRCAT_A", lstrcatW: "LSTRCAT_W",
    ExpandEnvironmentStringsW: "EXPAND_ENVIRONMENT_STRINGS_W",
    GetEnvironmentStringsW: "GET_ENVIRONMENT_STRINGS_W",
    SetEnvironmentStringsW: "SET_ENVIRONMENT_STRINGS_W",
    FreeEnvironmentStringsW: "FREE_ENVIRONMENT_STRINGS_W",
    HeapCreate: "HEAP_CREATE",
    GetProcessHeap: "GET_HEAP",
    HeapAlloc: "ntdll.RtlAllocateHeap",
    HeapReAlloc: "ntdll.RtlReAllocateHeap",
    HeapFree: "ntdll.RtlFreeHeap",
    HeapSize: "ntdll.RtlSizeHeap",
    HeapValidate: "HEAP_VALIDATE",
    EnterCriticalSection: "ENTER_CS",
    LeaveCriticalSection: "LEAVE_CS",
    ...Object.fromEntries(kernelbaseForwardNames.map(name => [name, "kernelbase." + name])),
    ...Object.fromEntries(Object.entries(ntdllForwardNames).map(([name, target]) => [name, "ntdll." + target])),
    WaitForSingleObjectEx: "WAIT_SINGLE_EX",
  },
  ntdll: {
    NtLoadDriver: "kernelbase.NtLoadDriver",
    RtlAdjustPrivilege: "kernelbase.RtlAdjustPrivilege",
    RtlImpersonateSelf: "kernelbase.RtlImpersonateSelf",
    NtDeviceIoControlFile: "kernelbase.NtDeviceIoControlFile",
    NtWaitForSingleObject: "NT_WAIT_SINGLE",
    RtlGetNtProductType: "kernelbase.RtlGetNtProductType",
    NtDelayExecution: "NT_DELAY_EXECUTION",
    EvtIntReportEventAndSourceAsync: "kernelbase.EvtIntReportEventAndSourceAsync",
    ShipAssert: "kernelbase.ShipAssert",
    RtlIsNameInUnUpcasedExpression: "kernelbase.RtlIsNameInUnUpcasedExpression",
    NtQuerySecurityObject: "kernelbase.NtQuerySecurityObject",
    NtQuerySecurityAttributesToken: "kernelbase.NtQuerySecurityAttributesToken",
    NtQueryEaFile: "kernelbase.NtQueryEaFile",
    RtlInitializeSidEx: "kernelbase.RtlInitializeSidEx",
    RtlGetNtSystemRoot: "kernelbase.RtlGetNtSystemRoot",
    ZwQueryVolumeInformationFile: "kernelbase.NtQueryVolumeInformationFile",
    NtQuerySystemEnvironmentValueEx: "kernelbase.NtQuerySystemEnvironmentValueEx",
    RtlIsApiSetImplemented: "kernelbase.RtlIsApiSetImplemented",
    NtSetSystemInformation: "kernelbase.NtSetSystemInformation",
    RtlGetPersistedStateLocation: "kernelbase.RtlGetPersistedStateLocation",
    NtQuerySecurityPolicy: "kernelbase.NtQuerySecurityPolicy",
    ZwFilterBootOption: "kernelbase.ZwFilterBootOption",
    RtlFindUnicodeSubstring: "kernelbase.RtlFindUnicodeSubstring",
    RtlStringFromGUIDEx: "kernelbase.RtlStringFromGUIDEx",
    RtlIsStateSeparationEnabled: "kernelbase.RtlIsStateSeparationEnabled",
    NtQueryVolumeInformationFile: "kernelbase.NtQueryVolumeInformationFile",
    NtFsControlFile: "kernelbase.NtFsControlFile",
    NtCancelSynchronousIoFile: "kernelbase.NtCancelSynchronousIoFile",
    RtlDosPathNameToNtPathName_U: "kernelbase.RtlDosPathNameToNtPathName_U",
    RtlDosPathNameToRelativeNtPathName_U_WithStatus: "kernelbase.RtlDosPathNameToRelativeNtPathName_U_WithStatus",
    RtlReleaseRelativeName: "kernelbase.RtlReleaseRelativeName",
    ...Object.fromEntries(rtlGuestExports.map((name) => [name, "RTL_GUEST_" + name])),
    NtGetWriteWatch: "NT_GET_WRITE_WATCH",
    NtResetWriteWatch: "NT_RESET_WRITE_WATCH",
    RtlCreateEnvironmentEx: "kernelbase.RtlCreateEnvironmentEx",
    RtlLoadString: "kernelbase.RtlLoadString",
    RtlRunOnceExecuteOnce: "kernelbase.RtlRunOnceExecuteOnce",
    RtlDosPathNameToNtPathName_U_WithStatus: "kernelbase.RtlDosPathNameToNtPathName_U_WithStatus",
    RtlCreateServiceSid: "bcrypt.ExecuteCreateServiceSid",
    // Wine aliases the AMD64 non-temporal export to the same copy implementation.
    RtlCopyMemoryNonTemporal: "RTL_GUEST_RtlCopyMemory",
    RtlEnterCriticalSection: "ENTER_CS",
    RtlLeaveCriticalSection: "LEAVE_CS",
    RtlGetCurrentPeb: "GET_PEB",
    NtAllocateVirtualMemory: "NT_ALLOC",
    NtSetInformationVirtualMemory: "kernelbase.NtSetInformationVirtualMemory",
    NtReadVirtualMemory: "kernelbase.NtReadVirtualMemory",
    NtFreeVirtualMemory: "NT_FREE",
    NtProtectVirtualMemory: "NT_PROTECT",
    NtQueueApcThread: "NT_QUEUE_USER_APC",
    NtLockVirtualMemory: "NT_LOCK_MEMORY",
    NtUnlockVirtualMemory: "NT_UNLOCK_MEMORY",
    NtFlushVirtualMemory: "NT_FLUSH_VIEW",
    NtQuerySystemInformation: "NT_QUERY_SYSTEM",
    NtQuerySystemInformationEx: "NT_QUERY_SYSTEM_EX",
    NtQueryObject: "NT_QUERY_OBJECT",
    NtDuplicateObject: "NT_DUP_OBJECT",
    CsrClientConnectToServer: "CSR_CONNECT_BASE",
    RtlAllocateHeap: "HEAP_ALLOC",
    RtlCreateHeap: "RTL_CREATE_HEAP",
    RtlDestroyHeap: "RTL_DESTROY_HEAP",
    RtlReAllocateHeap: "HEAP_REALLOC",
    RtlFreeHeap: "HEAP_FREE",
    RtlSizeHeap: "HEAP_SIZE",
    LdrGetDllHandle: "GET_DLL_HANDLE",
    LdrLoadDll: "LDR_LOAD_DLL",
    RtlTlsAlloc: "NT_TLS_ALLOC",
    RtlTlsFree: "NT_TLS_FREE",
    RtlTlsSetValue: "NT_TLS_SET",
    RtlFlsAlloc: "FLS_ALLOC",
    RtlFlsFree: "FLS_FREE",
    RtlFlsGetValue: "FLS_GET",
    RtlFlsSetValue: "FLS_SET",
    RtlProcessFlsData: "FLS_PROCESS",
    LdrGetProcedureAddress: "LDR_PROC",
    LdrGetProcedureAddressEx: "LDR_PROC_EX",
    LdrGetProcedureAddressForCaller: "LDR_PROC_CALLER",
    RtlFindActivationContextSectionString: "ACTCTX_FIND_STRING",
    RtlFindActivationContextSectionGuid: "ACTCTX_FIND_GUID",
    RtlQueryInformationActivationContext: "ACTCTX_QUERY",
    RtlQueryInformationActiveActivationContext: "ACTCTX_QUERY_ACTIVE",
    RtlQueryActivationContextApplicationSettings: "ACTCTX_QUERY_SETTINGS",
    RtlCreateActivationContext: "ACTCTX_CREATE",
    RtlGetActiveActivationContext: "ACTCTX_GET_ACTIVE",
    RtlActivateActivationContext: "ACTCTX_ACTIVATE",
    RtlDeactivateActivationContext: "ACTCTX_DEACTIVATE",
    RtlReleaseActivationContext: "ACTCTX_RELEASE",
    RtlImageNtHeader: "RTL_IMAGE_HEADER",
    RtlImageDirectoryEntryToData: "RTL_IMAGE_DIRECTORY",
    RtlImageRvaToSection: "RTL_IMAGE_SECTION",
    RtlImageRvaToVa: "RTL_IMAGE_RVA",
    RtlFindExportedRoutineByName: "RTL_FIND_DIRECT_EXPORT",
    RtlNtStatusToDosErrorNoTeb: "DOS_ERROR",
    RtlNtStatusToDosError: "RTL_DOS_ERROR_TEB",
    RtlGetLastNtStatus: "RTL_LAST_STATUS",
    RtlGetLastWin32Error: "LAST_ERROR",
    RtlSetLastWin32Error: "RTL_SET_LAST_ERROR",
    RtlRestoreLastWin32Error: "RTL_SET_LAST_ERROR",
    RtlSetLastWin32ErrorAndNtStatusFromNtStatus: "RTL_SET_ERROR_STATUS",
    LdrResolveDelayLoadedAPI: "RESOLVE_DELAY",
    RtlMultiByteToUnicodeN: "RTL_MB_TO_WIDE",
    RtlMultiByteToUnicodeSize: "RTL_MB_TO_WIDE_SIZE",
    RtlUnicodeToMultiByteN: "RTL_WIDE_TO_MB",
    RtlUnicodeToMultiByteSize: "RTL_WIDE_TO_MB_SIZE",
    RtlInitAnsiString: "RTL_INIT_ANSI",
    RtlInitAnsiStringEx: "RTL_INIT_ANSI_EX",
    RtlInitUnicodeString: "RTL_INIT_UNICODE",
    RtlInitUnicodeStringEx: "RTL_INIT_UNICODE_EX",
    RtlFreeAnsiString: "RTL_FREE_ANSI",
    RtlFreeUnicodeString: "RTL_FREE_UNICODE",
    RtlAnsiStringToUnicodeString: "RTL_ANSI_TO_UNICODE",
    RtlUnicodeStringToAnsiString: "RTL_UNICODE_TO_ANSI",
    RtlCreateUnicodeString: "RTL_CREATE_UNICODE",
    RtlCreateUnicodeStringFromAsciiz: "RTL_CREATE_UNICODE_ASCII",
    _vsnprintf: "RTL_VSNPRINTF",
    _vsnwprintf: "RTL_VSNWPRINTF",
    ...trailingNtdllServices,
    NtQueryVirtualMemory: "NT_QUERY_VIRTUAL_MEMORY",
    ZwQueryVirtualMemory: "NT_QUERY_VIRTUAL_MEMORY",
    NtImpersonateAnonymousToken: "NT_IMPERSONATE_ANONYMOUS",
    ZwImpersonateAnonymousToken: "NT_IMPERSONATE_ANONYMOUS",
    NtSuspendProcess: "NT_SUSPEND_PROCESS",
    ZwSuspendProcess: "NT_SUSPEND_PROCESS",
    NtResumeProcess: "NT_RESUME_PROCESS",
    ZwResumeProcess: "NT_RESUME_PROCESS",
    NtOpenThread: "NT_OPEN_THREAD",
    ZwOpenThread: "NT_OPEN_THREAD",
    NtOpenProcess: "NT_OPEN_PROCESS",
    ZwOpenProcess: "NT_OPEN_PROCESS",
    NtOpenThreadTokenEx: "NT_OPEN_THREAD_TOKEN_EX",
    ZwOpenThreadTokenEx: "NT_OPEN_THREAD_TOKEN_EX",
    NtOpenProcessTokenEx: "NT_OPEN_PROCESS_TOKEN_EX",
    ZwOpenProcessTokenEx: "NT_OPEN_PROCESS_TOKEN_EX",
    NtFilterToken: "NT_FILTER_TOKEN",
    ZwFilterToken: "NT_FILTER_TOKEN",
    NtSetInformationToken: "NT_SET_TOKEN",
    ZwSetInformationToken: "NT_SET_TOKEN",
    NtAdjustPrivilegesToken: "NT_ADJUST_PRIVILEGES",
    ZwAdjustPrivilegesToken: "NT_ADJUST_PRIVILEGES",
    ...addedNtdllServices,
    NtQueryInformationFile: "NT_QUERY_FILE_INFO",
    ZwQueryInformationFile: "NT_QUERY_FILE_INFO",
    ZwCreateSection: "NT_CREATE_SECTION",
    ZwMapViewOfSection: "NT_MAP_SECTION",
    ZwUnmapViewOfSection: "NT_UNMAP_SECTION",
    NtUnmapViewOfSectionEx: "NT_UNMAP_SECTION_EX",
    ZwUnmapViewOfSectionEx: "NT_UNMAP_SECTION_EX",
    ZwEnumerateValueKey: "NT_ENUM_REG_VALUE",
    ZwQueryKey: "NT_QUERY_REG_KEY",
    NtSetInformationFile: "NT_SET_FILE_INFO",
    NtOpenProcessToken: "NT_OPEN_QUERY_TOKEN",
    NtQueryInformationToken: "NT_QUERY_TOKEN",
    NtEnumerateValueKey: "NT_ENUM_REG_VALUE",
    NtQueryKey: "NT_QUERY_REG_KEY",
    NtDeleteKey: "NT_DELETE_REG_KEY",
    RtlSetHeapInformation: "RTL_SET_HEAP_INFO",
    NtOpenEvent: "NT_OPEN_EVENT",
    NtOpenMutant: "NT_OPEN_MUTANT",
    NtCompareObjects: "NT_COMPARE_OBJECTS",
    NtQueryDirectoryFile: "NT_QUERY_DIRECTORY_FILE",
    ZwQueryDirectoryFile: "NT_QUERY_DIRECTORY_FILE",
    NtClose: "NT_CLOSE",
    NtCreateIoCompletion: "NT_CREATE_IO_COMPLETION",
    NtAllocateReserveObject: "NT_ALLOCATE_IO_RESERVE",
    NtSetIoCompletion: "NT_SET_IO_COMPLETION",
    NtSetIoCompletionEx: "NT_SET_IO_COMPLETION_EX",
    NtRemoveIoCompletionEx: "NT_REMOVE_IO_COMPLETION_EX",
    NtCreateWaitCompletionPacket: "NT_CREATE_WAIT_PACKET",
    NtCancelWaitCompletionPacket: "NT_CANCEL_WAIT_PACKET",
    NtAssociateWaitCompletionPacket: "NT_ASSOCIATE_WAIT_PACKET",
    NtWaitForMultipleObjects: "NT_WAIT_MULTIPLE",
    NtAlpcCreatePort: "NT_ALPC_CREATE_PORT",
    NtAlpcDisconnectPort: "NT_ALPC_DISCONNECT_PORT",
    NtAlpcQueryInformation: "NT_ALPC_QUERY_PORT",
    NtGetCurrentProcessorNumber: "NT_CURRENT_PROCESSOR",
    NtFlushProcessWriteBuffers: "NT_FLUSH_PROCESS_WRITES",
    NtAlpcConnectPort: "NT_ALPC_CONNECT_PORT",
    NtAlpcConnectPortEx: "NT_ALPC_CONNECT_PORT_EX",
    NtAlpcAcceptConnectPort: "NT_ALPC_ACCEPT_PORT",
    NtAlpcSendWaitReceivePort: "NT_ALPC_SEND_RECEIVE",
    NtEnumerateKey: "NT_ENUM_REG_KEY",
    NtOpenSection: "NT_OPEN_SECTION",
    NtOpenKey: "NT_OPEN_REG_KEY",
    NtOpenKeyEx: "NT_OPEN_REG_KEY_EX",
    NtCreateKey: "NT_CREATE_REG_KEY",
    NtSetValueKey: "NT_SET_REG_VALUE",
    NtQueryValueKey: "NT_QUERY_REG_VALUE",
    ZwEnumerateKey: "NT_ENUM_REG_KEY",
    ZwClose: "NT_CLOSE",
    ZwQuerySystemInformation: "NT_QUERY_SYSTEM",
    ZwOpenKey: "NT_OPEN_REG_KEY",
    ZwQueryValueKey: "NT_QUERY_REG_VALUE",
    RtlGetNativeSystemInformation: "NT_QUERY_SYSTEM",
    RtlCheckSandboxedToken: "NT_CHECK_SANDBOXED_TOKEN",
    RtlLogUnexpectedCodepath: "RTL_LOG_UNEXPECTED_CODEPATH",
    NtQueryWnfStateData: "NT_QUERY_WNF",
    RtlSubscribeWnfStateChangeNotification: "RTL_SUBSCRIBE_WNF",
    RtlUnsubscribeWnfStateChangeNotification: "RTL_UNSUBSCRIBE_WNF",
    // Immutable guest WNF sources never queue calls, so removing the record
    // also guarantees completion.
    RtlUnsubscribeWnfNotificationWaitForCompletion: "RTL_UNSUBSCRIBE_WNF",
    RtlPublishWnfStateData: "RTL_PUBLISH_WNF",
    RtlIsMultiSessionSku: "RTL_IS_MULTISESSION_SKU",
    RtlQueryFeatureConfigurationChangeStamp: "kernelbase.ExecuteRtlQueryFeatureConfigurationChangeStamp",
    RtlQueryFeatureConfiguration: "kernelbase.ExecuteRtlQueryFeatureConfiguration",
    RtlQueryAllFeatureConfigurations: "kernelbase.ExecuteRtlQueryAllFeatureConfigurations",
    RtlRegisterFeatureConfigurationChangeNotification: "kernelbase.ExecuteRtlRegisterFeatureConfigurationChangeNotification",
    RtlUnregisterFeatureConfigurationChangeNotification: "kernelbase.ExecuteRtlUnregisterFeatureConfigurationChangeNotification",
    RtlQueryThreadPlaceholderCompatibilityMode: "kernelbase.ExecuteRtlQueryThreadPlaceholderCompatibilityMode",
    RtlSetThreadPlaceholderCompatibilityMode: "kernelbase.ExecuteRtlSetThreadPlaceholderCompatibilityMode",
    TpAllocPool: "kernelbase.ExecuteTpAllocPool",
    TpAllocWork: "kernelbase.ExecuteTpAllocWork",
    TpAllocWait: "kernelbase.ExecuteTpAllocWait",
    TpAllocTimer: "kernelbase.ExecuteTpAllocTimer",
    TpSetPoolThreadBasePriority: "kernelbase.ExecuteTpSetPoolThreadBasePriority",
    TpReleasePool: "kernelbase.CloseThreadpool",
    TpPostWork: "kernelbase.SubmitThreadpoolWork",
    TpSetWait: "kernelbase.SetThreadpoolWait",
    TpSetWaitEx: "kernelbase.SetThreadpoolWaitEx",
    TpSetTimer: "kernelbase.SetThreadpoolTimer",
    TpSetTimerEx: "kernelbase.SetThreadpoolTimerEx",
    TpSetPoolMaxThreads: "kernelbase.SetThreadpoolThreadMaximum",
    TpSetPoolMinThreads: "kernelbase.SetThreadpoolThreadMinimum",
    TpReleaseWork: "kernelbase.CloseThreadpoolWork",
    TpWaitForWork: "kernelbase.WaitForThreadpoolWorkCallbacks",
    TpReleaseWait: "kernelbase.CloseThreadpoolWait",
    TpWaitForWait: "kernelbase.WaitForThreadpoolWaitCallbacks",
    TpReleaseTimer: "kernelbase.CloseThreadpoolTimer",
    TpWaitForTimer: "kernelbase.WaitForThreadpoolTimerCallbacks",
    RtlIsDosDeviceName_U: "kernelbase.ExecuteRtlIsDosDeviceNameU",
    RtlGetFullPathName_UEx: "kernelbase.ExecuteRtlGetFullPathNameUEx",
    RtlpEnsureBufferSize: "kernelbase.ExecuteRtlpEnsureBufferSize",
    RtlNtPathNameToDosPathName: "kernelbase.ExecuteRtlNtPathNameToDosPathName",
    LdrResSearchResource: "kernelbase.ExecuteLdrResSearchResource",
    NtCreateNamedPipeFile: "NT_CREATE_PIPE",
    NtCreateFile: "NT_CREATE_FILE",
    NtReadFile: "NT_READ_FILE",
    ZwReadFile: "NT_READ_FILE",
    NtWriteFile: "NT_WRITE_FILE",
    NtQuerySection: "NT_QUERY_SECTION",
    ZwQuerySection: "NT_QUERY_SECTION",
    NtCreateJobObject: "NT_CREATE_JOB",
    ZwCreateJobObject: "NT_CREATE_JOB",
    NtOpenJobObject: "NT_OPEN_JOB",
    ZwOpenJobObject: "NT_OPEN_JOB",
    NtIsProcessInJob: "NT_PROCESS_IN_JOB",
    ZwIsProcessInJob: "NT_PROCESS_IN_JOB",
    NtAssignProcessToJobObject: "NT_ASSIGN_JOB",
    ZwAssignProcessToJobObject: "NT_ASSIGN_JOB",
    NtTerminateJobObject: "NT_TERMINATE_JOB",
    ZwTerminateJobObject: "NT_TERMINATE_JOB",
    NtQueryInformationJobObject: "NT_QUERY_JOB",
    ZwQueryInformationJobObject: "NT_QUERY_JOB",
    NtSetInformationJobObject: "NT_SET_JOB",
    ZwSetInformationJobObject: "NT_SET_JOB",
    ZwCreateFile: "NT_CREATE_FILE",
    NtOpenFile: "NT_OPEN_FILE",
    ZwOpenFile: "NT_OPEN_FILE",
    VerSetConditionMask: "kernelbase.VerSetConditionMask",
    RtlxAnsiStringToUnicodeSize: "RTL_GUEST_RtlAnsiStringToUnicodeSize",
    NtSignalAndWaitForSingleObject: "NT_SIGNAL_AND_WAIT",
    NtDeleteValueKey: "NT_DELETE_REG_VALUE",
    NtAlpcImpersonateClientOfPort: "NT_ALPC_IDENTIFY_CLIENT",
    NtOpenThreadToken: "NT_OPEN_THREAD_TOKEN",
    NtSetInformationThread: "NT_SET_THREAD_INFO",
    NtQueryInformationThread: "NT_QUERY_THREAD_INFO",
    NtGetContextThread: "NT_GET_THREAD_CONTEXT",
    NtDuplicateToken: "NT_DUP_TOKEN",
    NtPrivilegeCheck: "NT_PRIVILEGE_CHECK",
    RtlQueryPackageClaims: "kernelbase.RtlQueryPackageClaims",
    NtQueryInformationProcess: "kernelbase.NtQueryInformationProcess",
    ZwQueryInformationProcess: "kernelbase.NtQueryInformationProcess",
    RtlFormatCurrentUserKeyPath: "kernelbase.ExecuteRtlFormatCurrentUserKeyPath",
    NtSetInformationProcess: "kernelbase.NtSetInformationProcess",
    ZwSetInformationProcess: "kernelbase.NtSetInformationProcess",
  },
  advapi32: {
    RegDisablePredefinedCache: "kernelbase.RegDisablePredefinedCache",
    RegDisablePredefinedCacheEx: "kernelbase.RegDisablePredefinedCacheEx",
    SetSecurityInfo: "kernelbase.SetSecurityInfo",
    AddMandatoryAce: "kernelbase.AddMandatoryAce",
    EqualSid: "kernelbase.EqualSid",
    MapGenericMask: "kernelbase.MapGenericMask",
    CreateRestrictedToken: "kernelbase.CreateRestrictedToken",
    MakeSelfRelativeSD: "kernelbase.MakeSelfRelativeSD",
    GetSecurityInfo: "kernelbase.GetSecurityInfo",
    BuildExplicitAccessWithNameW: "kernelbase.BuildExplicitAccessWithNameW",
    BuildTrusteeWithSidW: "kernelbase.BuildTrusteeWithSidW",
    BuildTrusteeWithNameW: "kernelbase.BuildTrusteeWithNameW",
    BuildSecurityDescriptorW: "kernelbase.BuildSecurityDescriptorW",
    GetSecurityDescriptorControl: "kernelbase.GetSecurityDescriptorControl",
    GetSecurityDescriptorGroup: "kernelbase.GetSecurityDescriptorGroup",
    GetSecurityDescriptorOwner: "kernelbase.GetSecurityDescriptorOwner",
    GetSecurityDescriptorSacl: "kernelbase.GetSecurityDescriptorSacl",
    IsValidAcl: "kernelbase.IsValidAcl",
    IsValidSecurityDescriptor: "kernelbase.IsValidSecurityDescriptor",
    GetSecurityDescriptorLength: "kernelbase.GetSecurityDescriptorLength",
    SaferIdentifyLevel: "kernelbase.SaferIdentifyLevel",
    SaferGetLevelInformation: "kernelbase.SaferGetLevelInformation",
    AddAccessDeniedAce: "kernelbase.AddAccessDeniedAce",
    EventWriteEx: "kernelbase.EventWriteEx",
    RegDeleteTreeA: "kernelbase.RegDeleteTreeA",
    RegDeleteKeyExA: "kernelbase.RegDeleteKeyExA",
    IsTokenRestricted: "kernelbase.IsTokenRestricted",
    ImpersonateNamedPipeClient: "kernelbase.ImpersonateNamedPipeClient",
    CheckTokenMembership: "kernelbase.CheckTokenMembership",
    RegLoadMUIStringW: "kernelbase.RegLoadMUIStringW",
    RegGetKeySecurity: "kernelbase.RegGetKeySecurity",
    RegCreateKeyExA: "kernelbase.RegCreateKeyExA",
    RegCreateKeyA: "kernelbase.RegCreateKeyA",
    RegSetKeySecurity: "kernelbase.RegSetKeySecurity",
    SetFileSecurityW: "kernelbase.SetFileSecurityW",
    RegSetValueExA: "kernelbase.RegSetValueExA",
    RegEnumValueA: "kernelbase.RegEnumValueA",
    AddAce: "kernelbase.AddAce",
    GetAclInformation: "kernelbase.GetAclInformation",
    LookupPrivilegeValueW: "kernelbase.LookupPrivilegeValueW",
    LookupPrivilegeNameW: "kernelbase.LookupPrivilegeNameW",
    LookupPrivilegeValueA: "kernelbase.LookupPrivilegeValueA",
    LookupPrivilegeNameA: "kernelbase.LookupPrivilegeNameA",
    GetNamedSecurityInfoW: "kernelbase.GetNamedSecurityInfoW",
    SetNamedSecurityInfoW: "kernelbase.SetNamedSecurityInfoW",
    SetEntriesInAclW: "kernelbase.SetEntriesInAclW",
    LookupAccountSidW: "kernelbase.LookupAccountSidW",
    LookupAccountNameW: "kernelbase.LookupAccountNameW",
    GetUserNameW: "kernelbase.GetUserNameW",
    SaferCreateLevel: "kernelbase.SaferCreateLevel",
    SaferComputeTokenFromLevel: "kernelbase.SaferComputeTokenFromLevel",
    SaferCloseLevel: "kernelbase.SaferCloseLevel",
    RegisterEventSourceW: "kernelbase.RegisterEventSourceW",
    ReportEventW: "kernelbase.ReportEventW",
    DeregisterEventSource: "kernelbase.DeregisterEventSource",
    CryptSetProvParam: "cryptsp.CryptSetProvParam",
    CryptEncrypt: "cryptsp.CryptEncrypt",
    CryptGetDefaultProviderW: "cryptsp.CryptGetDefaultProviderW",
    CryptDecrypt: "cryptsp.CryptDecrypt",
    CryptDeriveKey: "cryptsp.CryptDeriveKey",
    CryptSetKeyParam: "cryptsp.CryptSetKeyParam",
    CryptVerifySignatureW: "cryptsp.CryptVerifySignatureW",
    CryptGetProvParam: "cryptsp.CryptGetProvParam",
    CryptEnumProvidersW: "cryptsp.CryptEnumProvidersW",
    CryptGetKeyParam: "cryptsp.CryptGetKeyParam",
    CryptGenKey: "cryptsp.CryptGenKey",
    CryptSignHashW: "cryptsp.CryptSignHashW",
    CryptExportKey: "cryptsp.CryptExportKey",
    CryptDestroyKey: "cryptsp.CryptDestroyKey",
    CryptGetUserKey: "cryptsp.CryptGetUserKey",
    CryptVerifySignatureA: "cryptsp.CryptVerifySignatureA",
    CryptImportKey: "cryptsp.CryptImportKey",
    CryptSetHashParam: "cryptsp.CryptSetHashParam",
    CryptAcquireContextA: "cryptsp.CryptAcquireContextA",
    CryptGenRandom: "cryptsp.CryptGenRandom",
    SystemFunction036: "bcrypt.ExecuteRtlGenRandom",
    CryptDuplicateHash: "cryptsp.CryptDuplicateHash",
    CryptDuplicateKey: "cryptsp.CryptDuplicateKey",
    CryptHashSessionKey: "cryptsp.CryptHashSessionKey",
    RegQueryInfoKeyA: "kernelbase.RegQueryInfoKeyA",
    RegQueryValueW: "kernelbase.RegQueryValueW",
    RegSetValueA: "kernelbase.RegSetValueA",
    RegNotifyChangeKeyValue: "kernelbase.RegNotifyChangeKeyValue",
    RegSetValueW: "kernelbase.RegSetValueW",
    RegSetKeyValueA: "kernelbase.RegSetKeyValueA",
    RegSetKeyValueW: "kernelbase.RegSetKeyValueW",
    DeleteAce: "kernelbase.DeleteAce",
    GetSidIdentifierAuthority: "kernelbase.GetSidIdentifierAuthority",
    AddAccessAllowedAceEx: "kernelbase.AddAccessAllowedAceEx",
    GetAce: "kernelbase.GetAce",
    GetSecurityDescriptorDacl: "kernelbase.GetSecurityDescriptorDacl",
    CryptAcquireContextW: "cryptsp.CryptAcquireContextW",
    CryptReleaseContext: "cryptsp.CryptReleaseContext",
    CryptCreateHash: "cryptsp.CryptCreateHash",
    CryptHashData: "cryptsp.CryptHashData",
    CryptDestroyHash: "cryptsp.CryptDestroyHash",
    CryptGetHashParam: "cryptsp.CryptGetHashParam",
    IsValidSid: "kernelbase.IsValidSid",
    CreateWellKnownSid: "kernelbase.CreateWellKnownSid",
    RegDeleteValueW: "kernelbase.RegDeleteValueW",
    CopySid: "kernelbase.CopySid",
    RegDeleteKeyW: "kernelbase.RegDeleteKeyW",
    AddAccessAllowedAce: "kernelbase.AddAccessAllowedAce",
    GetLengthSid: "kernelbase.GetLengthSid",
    InitializeAcl: "kernelbase.InitializeAcl",
    SetKernelObjectSecurity: "kernelbase.SetKernelObjectSecurity",
    FreeSid: "kernelbase.FreeSid",
    SetSecurityDescriptorDacl: "kernelbase.SetSecurityDescriptorDacl",
    InitializeSecurityDescriptor: "kernelbase.InitializeSecurityDescriptor",
    AllocateAndInitializeSid: "kernelbase.AllocateAndInitializeSid",
    SetThreadToken: "kernelbase.SetThreadToken",
    EventWrite: "kernelbase.EventWrite",
    RegDeleteTreeW: "kernelbase.RegDeleteTreeW",
    RegGetValueA: "kernelbase.RegGetValueA",
    SetTokenInformation: "kernelbase.SetTokenInformation",
    AdjustTokenPrivileges: "kernelbase.AdjustTokenPrivileges",
    AccessCheck: "kernelbase.AccessCheck",
    AreAllAccessesGranted: "kernelbase.AreAllAccessesGranted",
    AreAnyAccessesGranted: "kernelbase.AreAnyAccessesGranted",
    GetFileSecurityW: "kernelbase.GetFileSecurityW",
    GetSidSubAuthority: "sechost.GetSidSubAuthority",
    GetSidSubAuthorityCount: "sechost.GetSidSubAuthorityCount",
    RegOpenKeyW: "sechost.RegOpenKeyW",
    CreateProcessAsUserW: "sechost.CreateProcessAsUserW",
    DecryptFileW: "sechost.DecryptFileW",
    DuplicateEncryptionInfoFile: "sechost.DuplicateEncryptionInfoFile",
    AllocateLocallyUniqueId: "kernelbase.AllocateLocallyUniqueId",
    EventRegister: "ntdll.EtwEventRegister",
    EventEnabled: "ntdll.EtwEventEnabled",
    EventProviderEnabled: "ntdll.EtwEventProviderEnabled",
    EventSetInformation: "ntdll.EtwEventSetInformation",
    EventUnregister: "ntdll.EtwEventUnregister",
    EventWriteTransfer: "ntdll.EtwEventWriteTransfer",
    RegisterTraceGuidsA: "ntdll.EtwRegisterTraceGuidsA",
    RegisterTraceGuidsW: "ntdll.EtwRegisterTraceGuidsW",
    UnregisterTraceGuids: "ntdll.EtwUnregisterTraceGuids",
    EventActivityIdControl: "ntdll.EtwEventActivityIdControl",
    TraceMessage: "ntdll.EtwTraceMessage",
    GetTraceEnableLevel: "ntdll.EtwGetTraceEnableLevel",
    TraceEvent: "ntdll.EtwLogTraceEvent",
    GetTraceEnableFlags: "ntdll.EtwGetTraceEnableFlags",
    GetTraceLoggerHandle: "ntdll.EtwGetTraceLoggerHandle",
    OpenThreadToken: "kernelbase.OpenThreadToken",
    RevertToSelf: "kernelbase.RevertToSelf",
    RegOpenKeyExA: "kernelbase.RegOpenKeyExA",
    RegQueryValueExA: "kernelbase.RegQueryValueExA",
    RegEnumKeyExA: "kernelbase.RegEnumKeyExA",
    RegOpenKeyExW: "REG_OPEN",
    RegCreateKeyExW: "REG_CREATE",
    RegCreateKeyW: "kernelbase.RegCreateKeyW",
    RegEnumValueW: "kernelbase.RegEnumValueW",
    RegEnumKeyW: "kernelbase.RegEnumKeyW",
    RegEnumKeyExW: "kernelbase.RegEnumKeyExW",
    RegQueryInfoKeyW: "kernelbase.RegQueryInfoKeyW",
    RegGetValueW: "kernelbase.RegGetValueW",
    RegDeleteKeyExW: "kernelbase.RegDeleteKeyExW",
    RegQueryValueExW: "REG_QUERY",
    RegSetValueExW: "REG_WRITE",
    RegCloseKey: "REG_CLOSE",
    ConvertStringSecurityDescriptorToSecurityDescriptorW: "sechost.ConvertStringSecurityDescriptorToSecurityDescriptorW",
    ConvertStringSidToSidW: "sechost.ConvertStringSidToSidW",
    ConvertSidToStringSidW: "sechost.ConvertSidToStringSidW",
    ImpersonateLoggedOnUser: "kernelbase.ImpersonateLoggedOnUser",
    ImpersonateSelf: "kernelbase.ImpersonateSelf",
    ImpersonateAnonymousToken: "kernelbase.ImpersonateAnonymousToken",
    PrivilegeCheck: "kernelbase.PrivilegeCheck",
    DuplicateToken: "kernelbase.DuplicateToken",
    DuplicateTokenEx: "kernelbase.DuplicateTokenEx",
    IsTextUnicode: "kernelbase.IsTextUnicode",
    OpenProcessToken: "kernelbase.OpenProcessToken",
    GetTokenInformation: "kernelbase.GetTokenInformation",
  },
};
const privateGuiGates = {
  ExecuteSetUnhandledSoftwareFilter: "EXCHANGE_SOFTWARE_FILTER",
  ExecuteDirectUnhandledSoftwareFilter: "CALL_DIRECT_UNHANDLED_FILTER",
  DisplayIndexed: "DISPLAY_INDEXED",
  DisplayTicks: "DISPLAY_TICKS",
  DisplayAudio: "DISPLAY_AUDIO",
  InitWowTeb: "INIT_WOW_TEB",
  Wow64Module: "WOW64_MODULE",
  SurfaceOpen32: "SURFACE_OPEN32",
  RegisterDisplayClass: "DISPLAY_CLASS",
  RegisterDisplayClassAnsi: "DISPLAY_CLASS_ANSI",
  SurfaceOpen: "SURFACE_OPEN",
  SurfacePresent: "SURFACE_PRESENT",
  GuiRequest: "GUI_REQUEST",
  WindowStyleLong: "WINDOW_STYLE_LONG",
  WindowQuery: "WINDOW_QUERY",
  QueryGuiThreadInfo: "QUERY_GUI_THREAD_INFO",
  ReadGuestKeyboardState: "READ_GUEST_KEYBOARD_STATE",
  ReadGuestKeyState: "READ_GUEST_KEY_STATE",
  ChangeGuestFocus: "CHANGE_GUEST_FOCUS",
  BuildGuestHwndSiblings: "BUILD_GUEST_HWND_SIBLINGS",
  WindowGeometry: "WINDOW_GEOMETRY",
  RegisterUserAtom: "REGISTER_USER_ATOM",
  GetUserFormatName: "GET_USER_FORMAT_NAME",
  ReadDpi: "READ_DPI",
  GetUserClassName: "GET_USER_CLASS_NAME",
  ReadWindowCaption: "READ_WINDOW_CAPTION",
  WriteWindowCaption: "WRITE_WINDOW_CAPTION",
  CompositionCommit: "COMPOSITION_COMMIT",
  BuildGuestHwndList: "BUILD_GUEST_HWND_LIST",
  GuestWindowProperty: "GUEST_WINDOW_PROPERTY",
  GuestMonitor: "GUEST_MONITOR",
  ShellGuestRegistryOpen: "REG_OPEN",
  ShellGuestRegistryQuery: "REG_QUERY",
  ShellGuestRegistryClose: "REG_CLOSE",
  QueryGuestRegistryPathW: "REG_QUERY_PATH",
};

// The frame walker needs one private core entry, not a public NTDLL export.
const privateNtdllGates = {
  NtdllGuestRequest: "GUI_REQUEST",
  DebugPrintGuestRequest: "GUI_REQUEST",
  ExecuteResourceWait: "WAIT_SINGLE_EX",
  ExecuteWalkUnwind: "WALK_UNWIND",
  ExecuteDispatchSoftwareRaise: "DISPATCH_SOFTWARE_RAISE",
  ExecuteTerminateCxxRaise: "EXIT_PROCESS",
  ExecuteUnsupportedSoftwareRaise: "UNSUPPORTED_SOFTWARE_RAISE",
};
const appendedSoftwareGates=["EXCHANGE_SOFTWARE_FILTER","DISPATCH_SOFTWARE_RAISE","UNSUPPORTED_SOFTWARE_RAISE","CALL_DIRECT_UNHANDLED_FILTER"];
const traceExports = ["EtwEventRegister", "EtwEventSetInformation", "EtwEventUnregister", "EtwEventWriteTransfer",
  "EtwRegisterTraceGuidsA", "EtwRegisterTraceGuidsW", "EtwUnregisterTraceGuids", "EtwEventActivityIdControl", "EtwTraceMessage",
  "EtwGetTraceEnableLevel", "EtwLogTraceEvent", "EtwGetTraceEnableFlags", "EtwGetTraceLoggerHandle", "EtwEventWrite",
  "EtwEventWriteNoRegistration", "EtwEventEnabled", "EtwEventProviderEnabled", "EtwEventWriteFull"];
const avlExports=["RtlInitializeGenericTableAvl","RtlInsertElementGenericTableAvl","RtlLookupElementGenericTableAvl",
  "RtlDeleteElementGenericTableAvl","RtlEnumerateGenericTableWithoutSplayingAvl",
  "RtlNumberGenericTableElementsAvl","RtlIsGenericTableEmptyAvl"];
const disabledSqmExports = ["WinSqmAddToStream", "WinSqmAddToAverageDWORD",
  "WinSqmIncrementDWORD", "WinSqmAddToStreamEx"];
const nativeGuestExports = [...nativeLibraryExports, ...traceExports, ...userPfnExports, ...captureContextExports, ...stackWalkExports,
  "NtAllocateLocallyUniqueId", "ZwAllocateLocallyUniqueId", "NtQueryLicenseValue", "ZwQueryLicenseValue",
  ...softwareRaiseExports, ...vectoredExports, "RtlUnwindEx", ...resourceExports, ...alpcAttributeExports,
  "strlen", "strcmp", "strcpy_s", "_strnicmp", "tolower", "_wcsicmp", "wcslen", "wcsncmp", "iswspace", "wcsrchr",
  "wcschr", "SbSelectProcedure", "RtlIsMultiUsersInSessionSku", "wcscspn", "wcsstr",
  "RtlRestoreContext", "RtlUnwind", ...versionExports, ...avlExports, ...genericTableExports, ...debugPrintExports, ...disabledSqmExports,
  "memcmp", "memcpy", "memmove", "memset", "RtlQueryWnfStateData", "RtlQueryWnfStateDataWithExplicitScope", "__chkstk"];
// Wine's Zw names alias the matching Nt implementation. Windows AMD64
// also exposes RtlGetNativeSystemInformation at its Nt equivalent's RVA.
const nativeGuestAliases = {RtlGetNativeSystemInformation:"NtQuerySystemInformation"};
// Preserve existing gate order. New aliases reuse a gate or a forwarder
// and receive their own append-only ordinal in builtin-legacy-ordinals.
for (const [name,gate] of Object.entries(services.ntdll)) {
  if (!/^Nt[A-Z]/.test(name)) continue;
  const zw="Zw"+name.slice(2);
  if (services.ntdll[zw] && services.ntdll[zw]!==gate) throw Error("Mismatched ntdll alias "+zw);
  services.ntdll[zw]=gate;
  if (!gate.includes(".")) nativeGuestAliases[zw]=name;
}
export function builtinExports(dll) {
  return [...Object.keys(services[dll]), ...(dll === "ntdll" ? nativeGuestExports :
    dll === "kernel32" ? [...flsExports, ...pseudoHandleExports, ...startupInfoExports] : [])];
}

// Numeric PE ordinals are independent of breakpoint slots. Pinned from the
// exact former ordinary runtime, plus explicitly allocated append-only rows.
const pinnedBuiltinOrdinals=JSON.parse(readFileSync(join(import.meta.dirname,"builtin-legacy-ordinals.json"),"utf8"));
function pinBuiltinExports(dll,exports) {
  const pinned=pinnedBuiltinOrdinals[dll];
  if (!pinned) return exports;
  const rows=new Map(exports.map(entry=>[entry.split("=")[0],entry]));
  if (pinned.length!==exports.length || rows.size!==exports.length) throw Error("Unassigned "+dll+" PE ordinal");
  return pinned.map(([name,target],index)=>{
    const entry=target==="code"?name:name+"="+target;
    if (rows.get(name)!==entry) throw Error("Recheck pinned "+dll+" PE export "+name);
    return entry+" @"+(1+index);
  });
}

// Read only images we just linked. Export ordinals are pinned separately
// from the private gate numbers and the public NT service numbers.
export function linkedExports(image) {
  const u32=p=>image.readUInt32LE(p), nt=u32(0x3c), opt=nt+24;
  function sectionOf(rva,virtual=false) {
    let section=opt+image.readUInt16LE(nt+20);
    for (let i=0;i<image.readUInt16LE(nt+6);i++,section+=40) {
      const delta=rva-u32(section+12);
      const size=virtual ? u32(section+8) || u32(section+16) : u32(section+16);
      if (delta>=0 && delta<size) return section;
    }
  }
  function offset(rva) {
    const section=sectionOf(rva);
    if (section===undefined) throw Error("Invalid bundled export RVA");
    return u32(section+20)+rva-u32(section+12);
  }
  const pe32 = image.readUInt16LE(opt) === 0x10b;
  const directory = opt + (pe32 ? 96 : 112);
  const exp=u32(directory) && offset(u32(directory));
  const functions=exp && u32(exp+28) && offset(u32(exp+28));
  const rva=ordinal => u32(functions+4*(ordinal-u32(exp+16)));
  // Never synthesize bytes from virtual padding or cross a section. A direct
  // call can legitimately refer to an unexported leaf with no .pdata.
  function code(start,end=Infinity) {
    const section=sectionOf(start);
    if (section===undefined || !(u32(section+36)&0x20000000)) return;
    const at=offset(start);
    const length=Math.min(4096,end-start,u32(section+20)+u32(section+16)-at);
    if (length>0 && at+length<=image.length) return image.subarray(at,at+length);
  }
  // The build-only interpreter can exercise a reference to a global or
  // import slot. Only provide a non-executable, page-aligned PE section.
  // Preserve its initial bytes, zero-filled tail and write permission.
  function dataPage(rva) {
    const section=sectionOf(rva,true);
    if (section===undefined) return;
    const start=u32(section+12), flags=u32(section+36);
    if ((start&4095) || !(flags&0x40000000) || (flags&0x20000000)) return;
    const raw=u32(section+16), size=u32(section+8) || raw;
    const page=rva-start-(rva&4095), at=u32(section+20)+page;
    const length=Math.min(4096,raw-page,size-page);
    const bytes=Buffer.alloc(4096);
    if (length>0) {
      if (at+length>image.length) return;
      image.copy(bytes,0,at,at+length);
    }
    return {bytes,writable:!!(flags&0x80000000)};
  }
  function* exports() {
    if (!exp || !functions) return;
    const names=new Map();
    if (u32(exp+24)) {
      const strings=offset(u32(exp+32)), ordinals=offset(u32(exp+36));
      for (let i=0;i<u32(exp+24);++i) {
        const pos=offset(u32(strings+4*i)), index=image.readUInt16LE(ordinals+2*i);
        const list=names.get(index) ?? [];
        list.push(image.toString("ascii",pos,image.indexOf(0,pos)));
        names.set(index,list);
      }
    }
    for (let i=0;i<u32(exp+20);++i) {
      const ordinal=u32(exp+16)+i, start=rva(ordinal);
      if (!start) continue;
      const forward=start>=u32(directory) && start-u32(directory)<u32(directory+4);
      yield {ordinal, names:names.get(i) ?? [], rva:start, forward};
    }
  }
  function* codeExports(names) {
    for (const row of exports()) {
      if (row.forward || (names && !row.names.some(name => names.has(name)))) continue;
      const bytes=code(row.rva);
      if (bytes) yield {...row,bytes};
    }
  }
  function* unwind() {
    if (pe32) return;
    const size=u32(opt+140);
    if (!u32(opt+136) || !size) return;
    const table=offset(u32(opt+136));
    for (let p=table;p+12<=table+size;p+=12) {
      const start=u32(p), end=u32(p+4);
      if (end>start && code(start,end)) yield {rva:start, end};
    }
  }
  return {offset, rva, code, dataPage, exports, codeExports, unwind, entry:u32(opt+16)};
}

// The guest AMD64 service number is the position of a Zw entry in address
// order, independent of its PE ordinal and of Execute's private call gates.
function ntServiceTable(image,ntGates,work) {
  const {offset,rva:address}=linkedExports(image);
  // The remaining services use an existing PE implementation or forwarder.
  // AMD64 passes the first four arguments in registers.
  const peArgs={
    ZwAllocateLocallyUniqueId:1, ZwQueryLicenseValue:5, ZwCancelSynchronousIoFile:3,
    ZwDeviceIoControlFile:10, ZwFilterBootOption:5, ZwFsControlFile:10, ZwLoadDriver:1,
    ZwQueryEaFile:9, ZwQueryInformationProcess:5, ZwQuerySecurityAttributesToken:6,
    ZwQuerySecurityObject:5, ZwQuerySecurityPolicy:0, ZwQuerySystemEnvironmentValueEx:5,
    ZwQueryVolumeInformationFile:5, ZwReadVirtualMemory:5, ZwSetInformationProcess:4,
    ZwSetInformationVirtualMemory:6, ZwSetSystemInformation:3,
  };
  const rows=pinnedBuiltinOrdinals.ntdll.flatMap(([name],i)=>{
    if (!/^Zw[A-Z]/.test(name)) return [];
    const ordinal=i+1, rva=address(ordinal);
    return [{name,ordinal,rva}];
  }).sort((a,b)=>a.rva-b.rva);
  const entries=rows.map(({name,ordinal,rva},i)=>{
    if (!rva || rows[i-1]?.rva===rva) throw Error("Ambiguous ntdll entry "+name);
    const gate=services.ntdll[name];
    if (ntGates.has(gate)) {
      if (ntGates.get(gate)!==i || image.readUInt32LE(offset(rva)+4)!==i) throw Error("Misnumbered ntdll entry "+name);
      return "{"+gate+",0,0}";
    }
    if (!Object.hasOwn(peArgs,name)) throw Error("Missing ntdll service signature "+name);
    return "{0,"+ordinal+","+Math.max(0,peArgs[name]-4)+"}";
  });
  writeFileSync(join(work,"guest-nt-services.h"),
    rows.map(({name},i)=>"#define GUEST_"+name+" "+i+"\n").join(""));
  return "static const struct { unsigned gate,ordinal,stack_args; } nt_service[]={"+
    entries.join(",")+"};";
}

// Only scalar calls that already have a Wine/Wasm implementation and do
// not dispatch guest callbacks can take the small PE32 call gate. The
// ordinary WoW64 Unix dispatcher still handles the rest of the ABI.
export const wow64LeafGates = {
  GetProcessHeap: ["GET_HEAP",0],
  HeapAlloc: ["HEAP_ALLOC",3], HeapFree: ["HEAP_FREE",3],
  HeapReAlloc: ["HEAP_REALLOC",4], HeapSize: ["HEAP_SIZE",3],
  GetLastError: ["LAST_ERROR",0], SetLastError: ["RTL_SET_LAST_ERROR",1],
  GetCurrentProcessId: ["CURRENT_PID",0], GetCurrentThreadId: ["CURRENT_TID",0],
  QueryPerformanceCounter: ["RTL_QUERY_PERFORMANCE_COUNTER",1],
  QueryPerformanceFrequency: ["RTL_QUERY_PERFORMANCE_FREQUENCY",1],
  GetTickCount: ["DISPLAY_TICKS",0],
  IsBadReadPtr: ["BAD_READ_PTR",2], IsBadWritePtr: ["BAD_WRITE_PTR",2],
  IsBadCodePtr: ["BAD_CODE_PTR",1],
  lstrlenA: ["LSTRLEN_A",1], lstrlenW: ["LSTRLEN_W",1],
  lstrcpyA: ["LSTRCPY_A",2], lstrcpyW: ["LSTRCPY_W",2],
  lstrcatA: ["LSTRCAT_A",2], lstrcatW: ["LSTRCAT_W",2],
};

export function builtinGateLayout() {
  // An ordinary KernelBase PE calls this private guest-only provider; neither
  // the PE syscall namespace nor any prior core trap ordinal is changed.
  const initializeGuestCs = ["ExecuteGuestInitializeCriticalSectionEx","GUEST_INITIALIZE_CS_EX"];
  const setGuestEnvironmentW = ["ExecuteGuestSetEnvironmentVariableW","GUEST_SET_ENVIRONMENT_W"];
  const getGuestTickCount64 = ["ExecuteGuestGetTickCount64", "GUEST_GET_TICK_COUNT_64"];
  const guestVirtualMemory = [["ExecuteGuestAllocateVirtualMemory","NT_ALLOC"],
    ["ExecuteGuestFreeVirtualMemory","NT_FREE"], ["ExecuteGuestOfferMemory","GUEST_OFFER_MEMORY"]];
  const openGuestEvent = ["ExecuteGuestOpenEvent","NT_OPEN_EVENT"];
  const waitGuestObjects = [["ExecuteGuestWaitMultiple","NT_WAIT_MULTIPLE"],
    ["ExecuteGuestWaitSingle","NT_WAIT_SINGLE"]];
  const readWinRtError = ["ExecuteReadWinRtError","GUEST_READ_WINRT_ERROR"];
  const trailing = [...Object.values(trailingNtdllServices), ...appendedSoftwareGates,
    services.kernel32.TerminateProcess, initializeGuestCs[1], setGuestEnvironmentW[1],
    services.kernel32.WaitForSingleObjectEx,
    ...rtlGuestExports.slice(rtlGuestExports.indexOf("RtlDeleteCriticalSection"),rtlGuestExports.indexOf("LdrUnloadDll"))
      .map(name => "RTL_GUEST_" + name),
    ...Object.values(addedNtdllServices), getGuestTickCount64[1], "NT_QUERY_FILE_INFO", "NT_SET_FILE_INFO", "REG_CREATE",
    "NT_OPEN_QUERY_TOKEN", "NT_QUERY_TOKEN", "NT_ENUM_REG_VALUE", "NT_QUERY_REG_KEY", "NT_DELETE_REG_KEY",
    "RTL_SET_HEAP_INFO", "RTL_GUEST_LdrUnloadDll", "NT_OPEN_EVENT", "NT_CLOSE",
    "NT_CREATE_IO_COMPLETION", "NT_ALLOCATE_IO_RESERVE", "NT_SET_IO_COMPLETION",
    "NT_SET_IO_COMPLETION_EX", "NT_REMOVE_IO_COMPLETION_EX",
    "NT_CREATE_WAIT_PACKET", "NT_CANCEL_WAIT_PACKET", "NT_ASSOCIATE_WAIT_PACKET", "NT_WAIT_MULTIPLE",
    "RTL_GUEST_RtlTryEnterCriticalSection", "RTL_GUEST_RtlQueryDepthSList", "RTL_GUEST_RtlInterlockedPopEntrySList",
    "NT_ALPC_CREATE_PORT", "NT_ALPC_DISCONNECT_PORT", "NT_ALPC_QUERY_PORT",
    "RTL_GUEST_RtlActivateActivationContextUnsafeFast", "RTL_GUEST_RtlDeactivateActivationContextUnsafeFast",
    "NT_CURRENT_PROCESSOR", "NT_FLUSH_PROCESS_WRITES",
    "NT_ALPC_CONNECT_PORT", "NT_ALPC_ACCEPT_PORT", "NT_ALPC_SEND_RECEIVE", "NT_ENUM_REG_KEY",
    "RTL_GUEST_RtlGetDeviceFamilyInfoEnum", "CREATE_PROCESS_AS_USER",
    "RTL_GUEST_RtlConvertDeviceFamilyInfoToString", "RTL_GUEST_ApiSetQueryApiSetPresence",
    "RTL_GUEST_RtlSetBit", "RTL_GUEST_WinSqmIsOptedIn", "RTL_GUEST_RtlDllShutdownInProgress",
    "NT_OPEN_REG_KEY", "NT_QUERY_REG_VALUE", "NT_CHECK_SANDBOXED_TOKEN", "NT_DELETE_REG_VALUE",
    "NT_ALPC_IDENTIFY_CLIENT", "NT_OPEN_THREAD_TOKEN", "NT_SET_THREAD_INFO", "GUEST_OFFER_MEMORY",
    "NT_OPEN_SECTION", "RTL_GUEST_RtlIdnToAscii", "RTL_GUEST_RtlIdnToUnicode", "RTL_GUEST_RtlIdnToNameprepUnicode",
    "NT_ALPC_CONNECT_PORT_EX", "RTL_GUEST_RtlWaitOnAddress", "RTL_GUEST_RtlWakeAddressSingle",
    "RTL_GUEST_RtlWakeAddressAll", readWinRtError[1], "RTL_LOG_UNEXPECTED_CODEPATH", "NT_QUERY_WNF",
    "NT_SIGNAL_AND_WAIT", "RTL_SUBSCRIBE_WNF", "RTL_UNSUBSCRIBE_WNF", "NT_CREATE_FILE",
    "RTL_GUEST_RtlInitializeConditionVariable", "RTL_GUEST_RtlSetCriticalSectionSpinCount",
    "RTL_GUEST_RtlSleepConditionVariableCS", "RTL_GUEST_RtlNumberOfSetBitsUlongPtr",
    "NT_DUP_TOKEN", "NT_PRIVILEGE_CHECK", "RTL_GUEST_NtTerminateProcess",
    "NT_GET_WRITE_WATCH", "NT_RESET_WRITE_WATCH", "RTL_CREATE_HEAP", "RTL_DESTROY_HEAP", "NT_QUERY_THREAD_INFO",
    "RTL_GUEST_RtlCreateAcl", "RTL_GUEST_RtlValidAcl", "RTL_GUEST_RtlFirstFreeAce",
    "RTL_GUEST_RtlAddAccessAllowedAce", "RTL_GUEST_RtlAddAccessAllowedAceEx",
    "RTL_GUEST_RtlAddMandatoryAce", "RTL_GUEST_RtlIsCriticalSectionLockedByThread",
    "RTL_GUEST_RtlAnsiStringToUnicodeSize", "NT_OPEN_FILE", "RTL_PUBLISH_WNF", "RTL_IS_MULTISESSION_SKU",
    "NT_OPEN_MUTANT", "NT_COMPARE_OBJECTS", "NT_QUERY_DIRECTORY_FILE", "SUSPEND_THREAD", "NT_PULSE_EVENT", "LSTRLEN_A", "LSTRLEN_W", "NT_CREATE_PIPE", "SET_ENVIRONMENT_STRINGS_W", "NT_QUERY_SYSTEM_EX",
    "NT_LOCK_MEMORY", "NT_UNLOCK_MEMORY", "NT_FLUSH_VIEW",
    "NT_QUEUE_USER_APC", "RTL_GUEST_RtlGetAce", "RTL_GUEST_RtlDeleteAce",
    "RTL_GUEST_RtlQueryInformationAcl", "RTL_GUEST_RtlAddAccessDeniedAceEx",
    "RTL_GUEST_RtlAddAuditAccessAceEx", "RTL_GUEST_RtlAddAce",
    "RTL_GUEST_RtlGetThreadErrorMode", "RTL_GUEST_RtlSetThreadErrorMode", "RTL_GUEST_RtlAddRefActivationContext", "NT_WAIT_SINGLE", "REG_QUERY_PATH",
    "RTL_GUEST_RtlTryAcquireSRWLockShared", "WOW64_MODULE", "BAD_READ_PTR", "BAD_WRITE_PTR", "BAD_CODE_PTR", "NT_GET_THREAD_CONTEXT",
    "RTL_GUEST_RtlCreateEnvironment", "RTL_GUEST_RtlDestroyEnvironment",
    "RTL_GUEST_RtlSetEnvironmentVar", "RTL_GUEST_RtlQueryEnvironmentVariable", "RTL_GUEST_RtlExpandEnvironmentStrings",
    "RTL_GUEST_RtlSetEnvironmentVariable", "RTL_GUEST_RtlQueryEnvironmentVariable_U", "RTL_GUEST_RtlExpandEnvironmentStrings_U",
    "NT_OPEN_REG_KEY_EX", "NT_CREATE_REG_KEY", "NT_SET_REG_VALUE", "NT_WRITE_FILE",
    "NT_QUERY_SECTION","NT_CREATE_JOB","NT_OPEN_JOB","NT_PROCESS_IN_JOB","NT_ASSIGN_JOB",
    "NT_TERMINATE_JOB","NT_QUERY_JOB","NT_SET_JOB",
    "NT_FILTER_TOKEN","NT_SET_TOKEN","NT_ADJUST_PRIVILEGES",
    "NT_OPEN_THREAD","NT_OPEN_PROCESS","NT_OPEN_THREAD_TOKEN_EX","NT_OPEN_PROCESS_TOKEN_EX",
    "NT_SUSPEND_PROCESS","NT_RESUME_PROCESS",
    "NT_QUERY_VIRTUAL_MEMORY","NT_IMPERSONATE_ANONYMOUS",
    "FLS_PROCESS","RTL_GUEST_RtlFreeActivationContextStack",
    "CREATE_SELF_THREAD","CREATE_SELF_THREAD_EX",
    "RTL_GUEST_LdrLockLoaderLock","RTL_GUEST_LdrUnlockLoaderLock", "NT_READ_FILE",
    "LSTRCPY_A","LSTRCPY_W","LSTRCAT_A","LSTRCAT_W","NT_UNMAP_SECTION_EX","NT_DELAY_EXECUTION"];
  const gates = [...new Set([...Object.values(services), privateGuiGates, privateNtdllGates]
    .flatMap((symbols) => Object.values(symbols))
    .filter((gate) => !gate.includes(".") && !trailing.includes(gate))
    .concat(trailing))];
  return {gates, initializeGuestCs, setGuestEnvironmentW, getGuestTickCount64,
    guestVirtualMemory, openGuestEvent, waitGuestObjects, readWinRtError};
}

export function builtinLeafGates() {
  // These calls take register arguments and have a non-callback Wasm
  // implementation. Locks still enter Wine, including all waits and wakes.
  const leaves = new Set([
    ...Object.values(wow64LeafGates).map(([gate]) => gate),
    ...[
      "RtlInitializeSRWLock", "RtlAcquireSRWLockExclusive", "RtlAcquireSRWLockShared",
      "RtlTryAcquireSRWLockExclusive", "RtlTryAcquireSRWLockShared",
      "RtlReleaseSRWLockExclusive", "RtlReleaseSRWLockShared",
      "RtlEnterCriticalSection", "RtlTryEnterCriticalSection", "RtlLeaveCriticalSection",
    ].map(name => services.ntdll[name]),
  ]);
  if (leaves.has(undefined)) throw Error("Missing bundled leaf service");
  return leaves;
}

export function buildBuiltins(zig, wine, work, { gatesOnly = false } = {}) {
  const {gates, initializeGuestCs, setGuestEnvironmentW, getGuestTickCount64,
    guestVirtualMemory, openGuestEvent, waitGuestObjects, readWinRtError}=builtinGateLayout();
  // Encode argument count plus one so zero denotes an ordinary service.
  const leafGates=Object.values(wow64LeafGates).map(([name,count])=>{
    if (!gates.includes(name) || !Number.isInteger(count) || count<0 || count>4) throw Error("Invalid WoW64 leaf gate "+name);
    return "["+name+"]="+(count+1);
  });
  // Only the bundled ntdll's public Nt/Zw pairs have numbered entry
  // points. Never expose private gates through the syscall ABI.
  const ntGates=new Map();
  for (const [name,gate] of Object.entries(services.ntdll)) {
    if (/^Nt[A-Z]/.test(name) && !gate.includes(".") && services.ntdll["Zw"+name.slice(2)]===gate)
      ntGates.set(gate,ntGates.size);
  }
  writeFileSync(join(work, "services.h"), "enum { " + [...gates, "IMPORT_COUNT"].join(", ") + " };\n" +
    "static const unsigned char wow64_leaf[IMPORT_COUNT]={"+leafGates.join(",")+"};\n");
  // The browser backend is private to the guest ports. Do not create a PE
  // image or import library for these thunks: Windows has its own display.dll.
  function gateThunk(name, gate) {
    return [
      `.globl ${name}`,
      `${name}:`,
      `movabsq $(EXECUTE_STARTUP_BASE + EXECUTE_GATE_OFFSET + ${2 + 2 * indexOf(gates, gate)}), %rax`,
      "jmp *%rax",
    ];
  }
  writeFileSync(join(work, "guest-gui.S"), [
    '#include "layout.h"', ".text",
    ...[...Object.entries(privateGuiGates), initializeGuestCs, setGuestEnvironmentW, getGuestTickCount64,
      ...guestVirtualMemory, openGuestEvent, ...waitGuestObjects, readWinRtError].flatMap(([name, gate]) => [
      `.section .text$${name},"xr",discard,${name}`,
      ...gateThunk(name, gate),
    ]),
  ].join("\n") + "\n");
  runCommand([
    zig, "cc", "-target", "x86_64-windows-msvc", "-I", import.meta.dirname,
    "-c", "guest-gui.S", "-o", "guest-gui.obj",
  ], work);

  if (gatesOnly) return;
  const arrays = [];
  const leafThunks = [];
  const leaves = builtinLeafGates();
  for (const [dll, symbols] of Object.entries(services)) {
    const asm = ['#include "layout.h"', ".text"];
    const local = dll === "kernel32" ? tebFunctions : dll === "ntdll" ? ntdllTebFunctions : [];
    const exports = dll === "ntdll" ? [...nativeGuestExports] : dll === "kernel32" ? [...flsExports] : [];
    for (const [name, gate] of Object.entries(symbols)) {
      if (gate.includes(".")) {
        exports.push(`${name}=${gate}`);
        continue;
      }
      exports.push(name);
      if (local.includes(name)) continue;
      const alias = dll === "ntdll" && nativeGuestAliases[name];
      if (alias) asm.push(`.globl ${name}`, `.set ${name}, ${alias}`);
      else if (dll==="ntdll" && ntGates.has(gate) && name.startsWith("Nt")) {
        asm.push(".p2align 5", `.globl ${name}`, `${name}:`,
          ".byte 0x4c,0x8b,0xd1", // mov r10, rcx
          `movl $${ntGates.get(gate)}, %eax`,
          "testb $1, EXECUTE_SHARED_USER_DATA + 0x308", "jne 1f", "syscall", "ret",
          "1: int $0x2e", "ret");
      } else asm.push(...gateThunk(name, gate));
    }
    if (dll === "kernel32") {
      for (const name of flsGuestSymbols) asm.push(...gateThunk(name, services.ntdll[name]));
      for (const [alias, name] of Object.entries(startupInfoGuestSymbols))
        asm.push(...gateThunk(alias, services.ntdll[name]));
      exports.push(...pseudoHandleExports, ...startupInfoExports);
    }
    if (dll === "ntdll") {
      // Large AMD64 prologues call before subtracting RAX from RSP. Touch
      // each guard page from NT_TIB.StackLimit down to the new frame. Only
      // R10, R11 and flags may change, so stay in guest code.
      asm.push(".globl __chkstk", "__chkstk:",
        "leaq 8(%rsp), %r10", "subq %rax, %r10",
        "jnc 1f", "xorl %r10d, %r10d", // Saturate a wrapped target at zero.
        "1: movq %gs:16, %r11",
        "2: cmpq %r11, %r10", "jae 3f",
        "subq $4096, %r11", "cmpb $0, (%r11)", "jmp 2b",
        "3: ret");
      // Like Windows' retired SQM entry points, these void operations share
      // a single return instruction in the guest's always-opted-out profile.
      for (const name of disabledSqmExports) asm.push(`.globl ${name}`, `${name}:`);
      asm.push("ret");
      for (const [name, gate] of Object.entries(privateNtdllGates)) asm.push(...gateThunk(name, gate));
    }
    writeFileSync(join(work, "thunks.S"), asm.join("\n") + "\n");
    writeFileSync(
      join(work, "exports.def"),
      `LIBRARY ${dll}.dll
EXPORTS
` + pinBuiltinExports(dll,exports).join("\n"),
    );
    runCommand(
      [
        zig,
        "cc",
        "-target",
        "x86_64-windows-msvc",
        "-I",
        import.meta.dirname,
        "-c",
        "thunks.S",
        "-o",
        "thunks.obj",
      ],
      work,
    );
    runCommand(
      [
        zig,
        "lld-link",
        "/dll",
        "/noentry",
        "/machine:x64",
        "/nodefaultlib",
        "/dynamicbase",
        "/def:exports.def",
        "/out:" + dll + ".dll",
        "thunks.obj",
        ...(dll === "kernel32" ? [...buildKernel32Fls(zig,wine,work), ...buildKernel32PseudoHandles(zig,wine,work), ...buildKernel32StartupInfo(zig,wine,work)] : []),
        ...(dll === "ntdll" ? [
          buildNtdllTeb(zig, wine, work),
          buildNtdllProvider(zig, wine, work, "trace-provider"),
          buildNtdllProvider(zig, wine, work, "luid"),
          buildWnfQuery(zig, wine, work),
          buildDebugPrint(zig, wine, work),
          ...buildUnwindHandlers(zig, wine, work),
          ...buildNativeLibrary(zig, wine, work),
          buildUserPfn(zig, wine, work),
          buildResources(zig, wine, work),
          buildVersion(zig, wine, work),
          buildSwitchback(zig, wine, work),
          buildAvlTable(zig, work),
          buildWinePolicy(zig, wine, work),
          buildAlpcAttributes(zig, wine, work),
          buildCaptureContext(zig, wine, work),
          buildStackWalk(zig, wine, work),
          buildSoftwareRaise(zig, wine, work),
          "/map:software-raise.map",
        ] : []),
      ],
      work,
    );
    const data = readFileSync(join(work, dll + ".dll"));
    const linked = linkedExports(data);
    for (const [index,[name]] of pinnedBuiltinOrdinals[dll].entries()) {
      const gate = symbols[name];
      if (!leaves.has(gate) || local.includes(name)) continue;
      const rva = linked.rva(index+1), at = linked.offset(rva);
      if (data.readUInt16LE(at) !== 0xb848 || data.readUInt16LE(at+10) !== 0xe0ff)
        throw Error("Unexpected bundled leaf thunk "+dll+"!"+name);
      leafThunks.push("{"+Object.keys(services).indexOf(dll)+","+gate+","+rva+"}");
    }
    if (dll==="ntdll") {
      arrays.push(ntServiceTable(data,ntGates,work));
      const map=readFileSync(join(work,"software-raise.map"),"utf8");
      for (const [kind,label] of [["RETURN","Trusted"],["DEBUGGER","Debugger"],["ERROR","Error"]])
        arrays.push("#define EXECUTE_SOFTWARE_RAISE_"+kind+"_RVA "+
          linkedExceptionRva(data,map,"ExecuteSoftwareRaise"+label+"Return"));
      for (const name of ["Dispatch","Unhandled"])
        arrays.push("#define EXECUTE_"+name.toUpperCase()+"_MEMORY_FAULT_RVA "+
          linkedExceptionRva(data,map,"Execute"+name+"MemoryFault"));
    }
    arrays.push("static const unsigned char " + dll + "[] = {" + Array.from(data, String).join(",") + "};");
  }
  arrays.push(
    "static const struct { unsigned image, service, rva; } builtin_leaf_thunks[] = {" +
      leafThunks.join(",") + "};",
    "static const struct { const void *data; unsigned size; } builtin_images[] = {" +
      Object.keys(services)
        .map((dll) => "{" + dll + ",sizeof(" + dll + ")}")
        .join(",") +
      "};",
  );
  writeFileSync(join(work, "builtin-images.h"), arrays.join("\n"));
}

function buildSwitchback(zig,wine,work) {
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-D_NTSYSTEM_","-D__WINESRC__","-I",join(wine,"include"),
    "-c",join(import.meta.dirname,"../wine/ntdll/switchback.c"),"-o","switchback.obj"],work);
  return "switchback.obj";
}

function buildAvlTable(zig,work) {
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-c",join(import.meta.dirname,"../wine/ntdll/avl-table.c"),
    "-o","avl-table.obj"],work);
  return "avl-table.obj";
}

function buildNtdllProvider(zig, wine, work, name) {
  runCommand([zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-D_NTSYSTEM_", "-D__WINESRC__", "-I", join(wine, "include"),
    "-c", join(import.meta.dirname, "../wine/ntdll", name+".c"), "-o", name+".obj"], work);
  return name+".obj";
}

function buildWnfQuery(zig, wine, work) {
  runCommand([zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-mno-stack-arg-probe", "-D_NTSYSTEM_", "-D__WINESRC__", "-I", join(wine, "include"),
    "-c", join(import.meta.dirname, "../wine/ntdll/wnf-query.c"), "-o", "wnf-query.obj"], work);
  return "wnf-query.obj";
}
