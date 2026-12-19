import {writePageFaultFrame} from "./exception-build.js";
import {writeFreeThreadedMarshaler} from "../winrt/free-threaded-build.js";
import {guestDeleteTree} from "../dlls/registry-build.js";
import {buildUiautomationcoreI386} from "../dlls/uiautomationcore-build.js";
import {monikerSources,monikerExports,writeMonikers} from "../winrt/moniker-build.js";
import { buildPngReader } from "../dlls/png-read-build.js";
import { buildImageList32 } from "./imagelist-build.js";
import { buildDebugPrint } from "../ntdll/debug-print-build.js";
import { memoryForwards, rtl32, rtl32Forwards, writeNtdll32 } from "./ntdll-build.js";
import { adaptRunOnce } from "../ntdll/run-once.js";
import { writeAgileReference, writeApartmentSources } from "../winrt/apartment-build.js";
import { parameterizedIidExports, writeIidHash } from "../winrt/parameterized-iid-build.js";
import { writeCompoundStorage, writeOleConversion } from "../winrt/compound-storage-build.js";
import { writeReleaseMedium } from "../winrt/release-medium-build.js";
import { writeErrorInfo } from "../dlls/error-info-build.js";
import {prepareWinsock} from "../dlls/winsock-build.js";
import { importCatalog, wineSpec } from "../spec.js";
import { writeComData, stringExports } from "../winrt/com-data-build.js";
import { builtinGateLayout, wow64LeafGates } from "../../process/builtins-pe.js";
import { buildOleaut32I386 } from "../dlls/oleaut32-build.js";
import { buildCrt32 } from "./crt-build.js";
import { kernel, gdi, user as userExports, winmm } from "./exports.js";
import { writeFileSync, copyFileSync } from "node:fs";
import { buildD3D9Fixture } from "../d3d9/build-fixture.mjs";
import { join, dirname } from "node:path";
import { readText, runCommand, indexOf } from "../../build-tools.js";
// Build Wine's x86-64 WoW64 CPU transition and the supported i386 DLLs.

const here = import.meta.dirname;
const gui = join(dirname(here), "dlls");
// Browser-port imports use Wine's Unix-call ABI, separate from the Windows syscall table.
// Each entry specifies its i386 stack argument count and calling convention.
const cryptsp = {
  CryptAcquireContextW: 5,
  CryptAcquireContextA: 5,
  CryptReleaseContext: 2,
  CryptGetDefaultProviderW: 5,
  CryptEnumProvidersW: 6,
  CryptGetProvParam: 5,
  CryptGenRandom: 3,
  CryptCreateHash: 5,
  CryptHashData: 4,
  CryptHashSessionKey: 3,
  CryptGetHashParam: 5,
  CryptSetHashParam: 4,
  CryptDestroyHash: 1,
  CryptDuplicateHash: 4,
  CryptGenKey: 4,
  CryptGetUserKey: 3,
  CryptDeriveKey: 5,
  CryptImportKey: 6,
  CryptExportKey: 6,
  CryptGetKeyParam: 5,
  CryptDestroyKey: 1,
  CryptDuplicateKey: 4,
  CryptEncrypt: 7,
  CryptDecrypt: 6,
  CryptSignHashW: 6,
  CryptVerifySignatureW: 6,
  CryptVerifySignatureA: 6,
  CryptSetProvParam: 4,
  CryptSetKeyParam: 4,
};
const psapi = {
  EnumProcessModules:4, EnumProcessModulesEx:5, EnumProcesses:3,
  GetModuleBaseNameA:4, GetModuleBaseNameW:4, GetModuleFileNameExA:4, GetModuleFileNameExW:4,
  GetModuleInformation:4, GetProcessMemoryInfo:3,
};
const services = {
  kernel32: {
    WaitOnAddress: 4,
    WakeByAddressSingle: 1,
    WakeByAddressAll: 1,
    MulDiv: 3,
    ...Object.fromEntries(Object.entries(psapi).map(([name,count])=>["K32"+name,count])),
    CreateActCtxW: 1,
    AddRefActCtx: 1,
    ReleaseActCtx: 1,
    GetCurrentActCtx: 1,
    ActivateActCtx: 2,
    DeactivateActCtx: 2,
    QueryActCtxW: 7,
    IsProcessInJob: 3,
    QueryInformationJobObject: 5,
    SetThreadIdealProcessor: 2,
    IsThreadAFiber: 0,
    SwitchToThread: 0,
    SignalObjectAndWait: 4,
    HeapValidate: 3,
    GetDiskFreeSpaceA: 5, GetDiskFreeSpaceW: 5, lstrcmpiW: 2,
    LocalFileTimeToFileTime: 2,
    DosDateTimeToFileTime: 3,
    TzSpecificLocalTimeToSystemTime: 3,
    SetThreadLocale: 1,
    LCIDToLocaleName: 4,
    LocaleNameToLCID: 2,
    GetLocaleInfoEx: 4,
    GetUserDefaultLocaleName: 2,
    IsValidLocaleName: 1,
    ResolveLocaleName: 3,
    OpenFileMappingW: 3,
    OpenSemaphoreW: 3,
    OpenMutexW: 3,
    FlushViewOfFile: 2,
    VirtualLock: 2,
    VirtualUnlock: 2,
    OpenProcess: 3,
    OpenThread: 3,
    DuplicateHandle: 7,
    ProcessIdToSessionId: 2,
    GetSystemWindowsDirectoryW: 2,
    GetUserDefaultUILanguage: 0,
    GetSystemDefaultUILanguage: 0,
    GetThreadUILanguage: 0, SetThreadUILanguage: 1,
    GetUserPreferredUILanguages: 4, GetSystemPreferredUILanguages: 4,
    GetThreadPreferredUILanguages: 4, SetThreadPreferredUILanguages: 3,
    GetProcessPreferredUILanguages: 4, SetProcessPreferredUILanguages: 3,
    CreateMemoryResourceNotification: 1,
    GetCurrentPackageId: 2, GetCurrentPackageInfo: 4,
    GetCurrentPackageFullName: 2, GetCurrentPackageFamilyName: 2,
    GetCurrentPackagePath: 2, GetPackagePathByFullName: 3, GetCurrentApplicationUserModelId: 2,
    GetLongPathNameW: 3,
    FindResourceExW: 4,
    GetStringTypeExW: 5,
    GetStringScripts: 5,
    GetFileInformationByHandle: 2, GetFileInformationByHandleEx: 4, SetFileInformationByHandle: 4,
    ExitProcess: 1,
    TerminateProcess: 2,
    CreateProcessW: 10,
    GetExitCodeProcess: 2,
    ...Object.fromEntries(Object.entries(wow64LeafGates).map(([name,[,count]]) => [name,count])),
    HeapCreate: 3,
    HeapDestroy: 1,
    AcquireSRWLockExclusive: 1,
    ReleaseSRWLockExclusive: 1,
    TryAcquireSRWLockExclusive: 1,
    AcquireSRWLockShared: 1,
    ReleaseSRWLockShared: 1,
    TryAcquireSRWLockShared: 1,
    VirtualAlloc: 4, VirtualAllocEx: 5,
    VirtualFree: 3, VirtualFreeEx: 4,
    VirtualProtect: 4, VirtualProtectEx: 5,
    GetWriteWatch: 6, ResetWriteWatch: 2,
    FlushInstructionCache: 3,
    VirtualQuery: 3, VirtualQueryEx: 4,
    GetCurrentProcess: 0,
    GetCurrentThread: 0,
    GetSystemTimeAsFileTime: 1, GetSystemTimePreciseAsFileTime: 1,
    GetSystemTime: 1,
    GetLocalTime: 1,
    GetTimeZoneInformation: 1,
    GetDynamicTimeZoneInformation: 1,
    CompareFileTime: 2,
    FileTimeToSystemTime: 2,
    FileTimeToLocalFileTime: 2,
    SystemTimeToFileTime: 2,
    Sleep: 1,
    SleepEx: 2,
    GetCommandLineW: 0,
    WideCharToMultiByte: 8,
    FreeResource: 1,
    CloseHandle: 1,
    CreateFileA: 7,
    CreateFileW: 7,
    WriteFile: 5,
    ReadFile: 5,
    FindResourceA: 3,
    FindResourceW: 3,
    SizeofResource: 2,
    LoadResource: 2,
    LockResource: 1,
    MultiByteToWideChar: 6,
    GetPrivateProfileStringA: 6, GetPrivateProfileIntA: 4,
    GetProfileStringA: 5, GetProfileStringW: 5, GetProfileIntA: 3, GetProfileIntW: 3,
    WriteProfileStringA: 3, WriteProfileStringW: 3, WritePrivateProfileStringA: 4, WritePrivateProfileStringW: 4,
    GetACP: 0,
    GetThreadId: 1,
    GetThreadContext: 2,
    SetThreadContext: 2,
    GetExitCodeThread: 2,
    SuspendThread: 1,
    ResumeThread: 1,
    GetComputerNameW: 2,
    GetComputerNameExW: 3,
    GetComputerNameExA: 3,
    GetThreadPriority: 1,
    SetThreadPriority: 2,
    GetPriorityClass: 1,
    SetPriorityClass: 2,
    SetThreadAffinityMask: 2,
    GetShortPathNameW: 3,
    GetFileAttributesExW: 3,
    GetFileSizeEx: 2,
    CreateIoCompletionPort: 4, PostQueuedCompletionStatus: 4,
    GetQueuedCompletionStatus: 5, GetQueuedCompletionStatusEx: 6,
    OutputDebugStringW: 1,
    OutputDebugStringA: 1,
    GetProcessAffinityMask: 3,
    GetTempPathW: 2,
    GetTempFileNameW: 4,
    GetDriveTypeW: 1,
    GetVolumeInformationA: 8, GetVolumeInformationW: 8,
    GetDiskFreeSpaceExW: 4,
    CreateFileMappingW: 6,
    CreateFileMappingA: 6,
    MapViewOfFile: 5,
    MapViewOfFileEx: 6,
    SearchPathW: 6,
    UnmapViewOfFile: 1,
    GetCurrentDirectoryA: 2,
    DeleteFileA: 1,
    lstrcmpA: 2, lstrcmpiA: 2,
    lstrcmpW: 2,
    AreFileApisANSI: 0,
    GetFullPathNameA: 4,
    GetTempPathA: 2,
    GetLogicalDrives: 0,
    SystemTimeToTzSpecificLocalTime: 3,
    FindFirstFileExA: 6,
    FindFirstFileExW: 6,
    FindFirstFileA: 2,
    FindNextFileA: 2,
    FindFirstFileW: 2,
    FindNextFileW: 2,
    FindClose: 1,
    GetFileTime: 4,
    SetFileTime: 4,
    SetFileAttributesA: 2,
    SetFileAttributesW: 2,
    DeleteFileW: 1,
    RemoveDirectoryW: 1,
    MoveFileW: 2,
    MoveFileExW: 3,
    CopyFileW: 3,
    CreateDirectoryW: 2,
    GetFullPathNameW: 4,
    GetPrivateProfileStringW: 6,
    GetPrivateProfileIntW: 4,
    GetPrivateProfileSectionW: 4,
    GetPrivateProfileSectionNamesW: 3,
    LocalReAlloc: 3,
    LocalSize: 1,
    LocalLock: 1,
    LocalUnlock: 1,
    GlobalReAlloc: 3,
    GetStdHandle: 1,
    GetFileType: 1,
    SetStdHandle: 2,
    LocalAlloc: 2,
    LocalFree: 1,
    GlobalAlloc: 2,
    GlobalFree: 1,
    GlobalLock: 1,
    GlobalUnlock: 1,
    GlobalSize: 1,
    GlobalFlags: 1,
    GetFileSize: 2,
    SetFilePointer: 4,
    SetEndOfFile: 1, LockFile: 5, UnlockFile: 5, LockFileEx: 6, UnlockFileEx: 5,
    FlushFileBuffers: 1,
    SetDllDirectoryA: 1, SetDllDirectoryW: 1, GetDllDirectoryA: 2, GetDllDirectoryW: 2,
    AddDllDirectory: 1, RemoveDllDirectory: 1, SetDefaultDllDirectories: 1,
    GetCurrentDirectoryW: 2, SetCurrentDirectoryW: 1, SetCurrentDirectoryA: 1,
    GetFileAttributesA: 1,
    GetFileAttributesW: 1,
    GetWindowsDirectoryA: 2,
    GetSystemDirectoryA: 2,
    lstrcpynW: 3, lstrcpynA: 3,
    GetEnvironmentStringsW: 0,
    FreeEnvironmentStringsW: 1,
    SetEnvironmentVariableA: 2,
    SetEnvironmentVariableW: 2,
    GetEnvironmentVariableA: 3,
    GetEnvironmentVariableW: 3,
    ExpandEnvironmentStringsW: 3,
    GetStartupInfoW: 1,
    ReleaseMutex: 1,
    ReleaseSemaphore: 3,
    PulseEvent: 1,
    SetEvent: 1,
    ResetEvent: 1,
    WaitForSingleObject: 2,
    WaitForSingleObjectEx: 3,
    IsDebuggerPresent: 0,
    SetErrorMode: 1,
    AllocConsole: 0,
    FreeConsole: 0,
    WriteConsoleW: 5,
    GetConsoleMode: 2,
    SetConsoleMode: 2,
    GetConsoleTitleW: 2,
    SetConsoleTitleW: 1,
    AddAtomW: 1,
    FindAtomW: 1,
    FindAtomA: 1,
    DeleteAtom: 1,
    GlobalAddAtomW: 1,
    GlobalAddAtomA: 1,
    GlobalFindAtomW: 1,
    GlobalDeleteAtom: 1,
    CreateMutexExA: 4,
    CreateMutexExW: 4,
    CreateEventExA: 4,
    CreateEventExW: 4,
    CreateWaitableTimerExW: 4, SetWaitableTimer: 6, CancelWaitableTimer: 1,
    CreateSemaphoreExW: 6,
    CreateMutexA: 3,
    CreateMutexW: 3,
    CreateEventA: 4,
    CreateEventW: 4,
    CreateSemaphoreW: 4,
    GetVersion: 0,
    GetVersionExA: 1,
    GetVersionExW: 1,
    VerifyVersionInfoW: 4,
    GetProcessId: 1,
    QueryFullProcessImageNameW: 4, QueryDosDeviceW: 3,
    CreateToolhelp32Snapshot: 2,
    Process32First: 2, Process32Next: 2, Process32FirstW: 2, Process32NextW: 2,
    Module32First: 2, Module32Next: 2, Module32FirstW: 2, Module32NextW: 2,
    Thread32First: 2, Thread32Next: 2,
    Heap32ListFirst: 2, Heap32ListNext: 2, Heap32First: 3, Heap32Next: 1,
    IsWow64Process: 2,
    IsWow64Process2: 3,
    Wow64DisableWow64FsRedirection: 1,
    Wow64EnableWow64FsRedirection: 1,
    Wow64RevertWow64FsRedirection: 1,
    GetWindowsDirectoryW: 2,
    GetSystemDirectoryW: 2,
    GetSystemWow64DirectoryW: 2, GetSystemWow64DirectoryA: 2,
    GetSystemWow64Directory2W: 3, GetSystemWow64Directory2A: 3,
    GetDateFormatW: 6,
    GetDateFormatEx: 7, GetTimeFormatEx: 6, GetNLSVersionEx: 3,
    GetCalendarInfoW: 6, GetCalendarInfoEx: 7,
    GetTimeFormatW: 6,
    IsDBCSLeadByteEx: 2,
    ReadProcessMemory: 5,
    SetFilePointerEx: 5,
    IsProcessorFeaturePresent: 1,
    GlobalMemoryStatusEx: 1,
    GetOEMCP: 0,
    GetCPInfo: 2,
    IsValidCodePage: 1,
    IsDBCSLeadByte: 1,
    GetLocaleInfoA: 4,
    GetLocaleInfoW: 4,
    GetThreadLocale: 0,
    GetUserDefaultLCID: 0,
    GetSystemDefaultLCID: 0,
    GetSystemDefaultLangID: 0,
    GetUserDefaultLangID: 0,
    IsValidLocale: 2,
    LCMapStringA: 6,
    LCMapStringW: 6,
    LCMapStringEx: 9, CompareStringEx: 9, FindNLSStringEx: 10,
    CompareStringA: 6,
    CompareStringW: 6,
    CompareStringOrdinal: 5,
    GetStringTypeW: 4,
    GetDateFormatA: 6,
    GetTimeFormatA: 6,
    GetConsoleCP: 0,
    GetConsoleOutputCP: 0,
    GetSystemInfo: 1, GetLogicalProcessorInformation: 2,
    GetNativeSystemInfo: 1,
    GetOsSafeBootMode: 1,
    GetSystemDEPPolicy: 0, GetProcessDEPPolicy: 3, GetProcessMitigationPolicy: 4,
    SetProcessDEPPolicy: 1,
    RegisterGPNotificationInternal: 2, UnregisterGPNotificationInternal: 1,
    GetNumaHighestNodeNumber: 1,
    GetCurrentProcessorNumber: 0,
    SetThreadErrorMode: 2,
    GetThreadErrorMode: 0,
    GetThreadTimes: 5,
    GetProcessTimes: 5,
    GetProcessWorkingSetSize: 3, GetProcessWorkingSetSizeEx: 4,
    SetProcessWorkingSetSize: 3, SetProcessWorkingSetSizeEx: 4,
    OpenEventW: 3,
    OpenEventA: 3,
    WaitForMultipleObjectsEx: 5,
    WaitForMultipleObjects: 4,
    FlushProcessWriteBuffers: 0,
    EncodePointer: 1,
    DecodePointer: 1,
  },
  gdi32: {
    ...gdi,
    CreateEnhMetaFileA: 4, CreateEnhMetaFileW: 4, CloseEnhMetaFile: 1, DeleteEnhMetaFile: 1,
    GetEnhMetaFileBits: 3, SetEnhMetaFileBits: 2, GetEnhMetaFileHeader: 3,
    GetEnhMetaFileDescriptionA: 3, GetEnhMetaFileDescriptionW: 3, GdiComment: 3,
    GetMetaFileBitsEx: 3, SetMetaFileBitsEx: 2, GetMetaFileA: 1, GetMetaFileW: 1,
    CopyMetaFileA: 2, CopyMetaFileW: 2, DeleteMetaFile: 1,
    GetEnhMetaFileA: 1, GetEnhMetaFileW: 1, CopyEnhMetaFileA: 2, CopyEnhMetaFileW: 2,
    GetClipBox: 2,
    DisplayMenu: 1,
    DisplayDC: 4,
    DisplayWindowDC: 1,
    ExecuteGdiHandleCount: 0,
    ExecuteBorrowWindowDC: 1,
    ExecuteReturnWindowDC: 2,
    ExecuteWindowFromDC: 1,
    ExecuteLayeredWindowPixels: 8, ExecuteDrawArgb: 10,
    GetPixel: 3,
    TranslateCharsetInfo: 3,
    GetTextExtentPoint32W: 4,
    DisplayBits: 1,
    DisplayFreeDC: 1,
    DisplayResizeDC: 3,
    PatBlt: 6,
    SelectObject: 2,
    CreateSolidBrush: 1,
  },
  version: {
    GetFileVersionInfoSizeW: 2, GetFileVersionInfoW: 4, VerQueryValueW: 4,
    VerLanguageNameA: 3, VerLanguageNameW: 3,
  },
  shlwapi: {
    PathAppendW: 2,
    PathIsFileSpecW: 1,
    PathFindNextComponentW: 1,
    PathGetDriveNumberW: 1,
    PathIsUNCServerW: 1,
    PathIsNetworkPathW: 1,
    PathFileExistsA: 1, PathFileExistsW: 1,
    PathStripPathW: 1,
    PathIsPrefixW: 2,
    PathMatchSpecW: 2, PathMatchSpecExW: 3,
    PathMatchSpecA: 2, PathMatchSpecExA: 3,
    PathCommonPrefixW: 3,
    PathGetArgsW: 1,
    PathIsRootW: 1,
    PathIsSameRootW: 2,
    PathQuoteSpacesW: 1,
    PathRemoveBlanksW: 1,
    PathSkipRootW: 1,
    PathStripToRootW: 1,
    PathUnquoteSpacesW: 1,
    UrlIsOpaqueW: 1,
    PathIsUNCServerShareW: 1,
    PathFindExtensionW: 1,
    PathFindFileNameW: 1,
    PathIsURLW: 1,
    PathIsUNCW: 1,
    PathIsRelativeW: 1,
    PathAddBackslashW: 1,
    PathRemoveFileSpecW: 1,
    PathRemoveBackslashW: 1,
    PathRemoveExtensionW: 1,
    PathCanonicalizeW: 2,
    PathCombineW: 3,
    UrlIsW: 2,
    UrlCanonicalizeW: 4,
    UrlCombineW: 5,
    UrlCreateFromPathW: 4,
    PathCreateFromUrlW: 4,
    UrlGetPartW: 5,
    UrlEscapeW: 4,
    UrlUnescapeW: 4,
    StrChrW: 2,
    StrRChrW: 3,
    StrCmpW: 2,
    StrCmpIW: 2,
    StrCmpNW: 3,
    StrStrW: 2,
    StrToIntW: 1,
  },
  shfolder: { SHGetFolderPathW: 5, SHGetSpecialFolderPathW: 4, SHGetKnownFolderPath: 4, SHGetFolderPathEx: 5 },
  advapi32: {
    AllocateLocallyUniqueId: 1,
    LookupPrivilegeValueW: 3,
    LookupPrivilegeValueA: 3,
    LookupPrivilegeNameW: 4,
    LookupPrivilegeNameA: 4,
    AdjustTokenPrivileges: 6,
    PrivilegeCheck: 3,
    ...cryptsp,
    ConvertSidToStringSidW: 2,
    ConvertStringSidToSidW: 2,
    ConvertStringSecurityDescriptorToSecurityDescriptorW: 4,
    RegisterEventSourceW: 2,
    DeregisterEventSource: 1,
    ReportEventW: 9,
    GetTokenInformation: 5,
    OpenThreadToken: 4,
    SetThreadToken: 2,
    RevertToSelf: 0,
    DuplicateToken: 3,
    DuplicateTokenEx: 6,
    InitializeSecurityDescriptor: 2,
    SetSecurityDescriptorDacl: 4,
    GetSecurityDescriptorDacl: 4,
    InitializeAcl: 3,
    AddAccessAllowedAce: 4,
    AddAccessAllowedAceEx: 5,
    DeleteAce: 2,
    GetAce: 3,
    IsValidSid: 1,
    CheckTokenMembership: 3, CheckTokenMembershipEx: 4,
    CopySid: 3,
    GetLengthSid: 1,
    GetSidIdentifierAuthority: 1,
    GetSidSubAuthority: 2,
    GetSidSubAuthorityCount: 1,
    CreateWellKnownSid: 4,
    AllocateAndInitializeSid: 11,
    FreeSid: 1,
    OpenProcessToken: 3,
    RegOpenKeyA: 3,
    RegOpenKeyW: 3,
    RegOpenKeyExA: 5,
    RegOpenKeyExW: 5,
    RegCreateKeyA: 3,
    RegCreateKeyW: 3,
    RegCreateKeyExA: 9,
    RegCreateKeyExW: 9,
    RegQueryInfoKeyA: 12,
    RegQueryInfoKeyW: 12,
    RegEnumKeyExA: 8,
    RegEnumKeyExW: 8,
    RegEnumValueA: 8,
    RegEnumValueW: 8,
    RegGetValueA: 7,
    RegGetValueW: 7,
    RegQueryValueExA: 6,
    RegQueryValueExW: 6,
    RegSetValueExA: 6,
    RegSetValueExW: 6,
    RegDeleteKeyA: 2,
    RegDeleteKeyW: 2,
    RegDeleteKeyExA: 4,
    RegDeleteKeyExW: 4,
    RegDeleteValueA: 2,
    RegDeleteValueW: 2,
    RegCloseKey: 1,
    RegNotifyChangeKeyValue: 5,
    EventRegister: 4,
    EventUnregister: 2,
    EventEnabled: 3,
    EventProviderEnabled: 5,
    EventWrite: 5,
    EventWriteTransfer: 7,
    EventSetInformation: 5,
    GetUserNameW: 2,
  },
  rpcrt4: {
    UuidCreate: 1, UuidCreateNil: 1,
    UuidToStringA: 2, UuidToStringW: 2, UuidFromStringA: 2, UuidFromStringW: 2,
    RpcStringFreeA: 1, RpcStringFreeW: 1,
  },
  ole32: {
    CoCreateGuid: 1,
  },
  cryptsp,
  bcrypt: {
    BCryptOpenAlgorithmProvider: 4, BCryptCloseAlgorithmProvider: 2,
    BCryptGetFipsAlgorithmMode: 1, BCryptGenRandom: 4, BCryptGetProperty: 6,
    BCryptCreateHash: 7, BCryptHashData: 4, BCryptFinishHash: 4, BCryptDestroyHash: 1,
  },
  psapi,
  ntdll: {
    RtlCreateEnvironment: 2, RtlCreateEnvironmentEx: 3, RtlDestroyEnvironment: 1,
    RtlSetEnvironmentVar: 5, RtlQueryEnvironmentVariable: 6, RtlExpandEnvironmentStrings: 6,
    RtlSetEnvironmentVariable: 3, RtlQueryEnvironmentVariable_U: 3, RtlExpandEnvironmentStrings_U: 4,
    RtlDllShutdownInProgress: 0,
    NtAllocateVirtualMemory: 6, NtFreeVirtualMemory: 4, NtProtectVirtualMemory: 5, NtUnmapViewOfSection: 2,
    NtGetWriteWatch: 7, NtResetWriteWatch: 3, NtQuerySystemTime: 1,
    NtQueryInformationProcess: 5,
    NtGetContextThread: 2,
    NtSetContextThread: 2,
    RtlGetVersion: 1, RtlVerifyVersionInfo: 4, NtQuerySystemInformation: 4, NtQueryInformationThread: 5, RtlNtStatusToDosError: 1,
    RtlLogUnexpectedCodepath: 1, RtlDowncaseUnicodeChar: 1, RtlUpcaseUnicodeChar: 1,
    RtlCompareUnicodeStrings: 5,
    RtlIpv4StringToAddressW: 4, RtlIpv6StringToAddressW: 3, RtlIpv4AddressToStringW: 2,
    RtlIpv6AddressToStringExW: 5,
    ApiSetQueryApiSetPresence: 2, ApiSetQueryApiSetPresenceEx: 3,
  },
  wtsapi32: {
    WTSRegisterSessionNotification: 2, WTSRegisterSessionNotificationEx: 3,
    WTSUnRegisterSessionNotification: 1, WTSUnRegisterSessionNotificationEx: 2,
    WTSQuerySessionInformationA: 5, WTSQuerySessionInformationW: 5,
    WTSEnumerateProcessesA: 5, WTSEnumerateProcessesW: 5,
    WTSEnumerateProcessesExA: 5, WTSEnumerateProcessesExW: 5,
    WTSFreeMemory: 1, WTSFreeMemoryExA: 3, WTSFreeMemoryExW: 3,
  },
  kernelbase: {},
};
// These C ABI thunks are linked into the guest adapters, never imported by DLL name.
const privateGdi = { GuestFontList: 5 };
const gdiPorts = { EnumFontFamiliesExW: 5, EnumFontsW: 4, CreateFontW: 14, CreateFontA: 14,
  GetTextExtentPointW: 4, GetTextExtentPointA: 4,
  EnumEnhMetaFile: 5, EnumMetaFile: 4, PlayEnhMetaFileRecord: 4, PlayEnhMetaFile: 3 };
const registryPorts = { RegDeleteTreeW: 2, RegEnumKeyA: 4, RegEnumKeyW: 4,
  RegQueryValueA: 4, RegQueryValueW: 4, RegSetKeyValueA: 6, RegSetKeyValueW: 6,
  RegSetValueA: 5, RegSetValueW: 5 };
const privateKernel = { GuestLocaleList: 6, GuestOpenDatafile: 2, GuestFreeDatafile: 1, GuestWaitAddress: 4, GuestGuiRequest: 4, GuestCriticalWait: 1, GuestCriticalWake: 1, GuestRaiseStatus: 1, GuestModule: 4,
  GuestCreateThread: 7, GuestExitThread: 1, GuestConsoleIgnore: 1, GuestTicks64: 1, GuestXStateFeatures: 1,
  GuestStatusToError: 1, GuestFormatInsert: 4 };
const privateGui = { WriteWindowCaption: 2, ReadWindowCaption: 3, BuildGuestHwndList: 5, GuestImageDirectory: 4, RegisterUserAtom: 1, GuestColorBrush: 2,
  GuestMapWindowPoints: 4, GuestStatusToError: 1, GuestDoubleClickTime: 0,
  GuestWindowProperty: 4, GuestMonitor: 3, ReadDpi: 2, GuestSystemFont: 1, GuestMapKey: 2, GuestKeyboardType: 1,
  WindowQuery: 3, GuestWindowLong: 4, GetUserClassName: 3, GetUserFormatName: 3, GuestUnicodeToMultiByteN: 5,
  ReadGuestKeyState: 1, DisplayTicks: 0, DisplayAudio: 2, GuestAudioWait: 2, RegisterDisplayClass: 2, RegisterDisplayClassAnsi: 2, GuiRequest: 4, SurfacePresent: 3 };
// The optional test is [one-based argument number, value]. A mismatch
// retains the ordinary Unix dispatcher, including its stack switch.
const directCalls = {
  kernel32: { ReadFile: ["READ_FILE"], WriteFile: ["WRITE_FILE"] },
  private: { DisplayTicks: ["DISPLAY_TICKS"], DisplayAudio: ["DISPLAY_AUDIO"],
    GuiRequest: ["GUI_REQUEST",2,0xffff0101] },
};
export function buildWow64(zig, wine, work, out) {
  // Reserve 0x64000000..0x657fffff for service DLLs. The CRT starts at 0x65800000.
  if (Object.keys(services).length>24) throw Error("WoW64 service DLL base range exhausted");
  function runZig(...args) {
    runCommand([zig, ...args], work);
  }
  // Wine's contract table is also available without a Windows daemon.
  const apiSets=[];
  for (const match of readText(join(wine,"dlls/apisetschema/apisetschema.spec"))
        .matchAll(/^apiset\s+((?:api|ext)-[\w-]+)-\d+\s*=\s*([\w.-]+\.dll)\b/gmi))
    apiSets.push([match[1].toLowerCase(),match[2].toLowerCase()]);
  if (!apiSets.length) throw Error("Empty Wine API set table");
  writeFileSync(join(out,"wow64-imports.js"),importCatalog(wine,true,[...Object.keys(services), "user32", "msvcrt", "dsound", "winmm", "shell32", "dbghelp",
    "ws2_32", "iphlpapi", "netutils", "wkscli", "d3d9", "dinput8", "wininet", "avifil32", "oleaut32", "urlmon", "uxtheme", "imm32", "msctf", "dwmapi", "wintrust", "gdiplus", "uiautomationcore", "combase", "shcore", "crypt32", "comctl32", "comdlg32", "ucrtbase"])+
    "wow64Imports.apiSets = new Map("+JSON.stringify(apiSets)+");\n");
  const cpu = readText(join(wine, "dlls/wow64cpu/cpu.c"));
  const syscall = readText(join(wine, "dlls/wow64/syscall.c"));
  const gdiSource=readText(join(wine,"dlls/wow64win/gdi.c"));
  const bitmapType=indexOf(gdiSource,"typedef struct\n{\n    INT   bmType;");
  const getObject=wineFunction(gdiSource,"wow64_NtGdiExtGetObjectW");
  const bitmapCase=indexOf(getObject,"case NTGDI_OBJ_BITMAP:");
  writeFileSync(join(work,"wine-getobject32.inc"),
    gdiSource.slice(bitmapType,indexOf(gdiSource,"} BITMAP32;",bitmapType)+11)+
    "\nstatic int bitmap_object32(HGDIOBJ handle,INT count,void *buffer)\n"+
    getObject.slice(bitmapCase+"case NTGDI_OBJ_BITMAP:".length,indexOf(getObject,"case NTGDI_OBJ_PEN:",bitmapCase))
      .replace("NtGdiExtGetObjectW(","GetObjectW("));
  const user = readText(join(wine, "dlls/wow64win/user.c"));
  const header = readText(join(wine, "dlls/wow64win/wow64win_private.h"));
  function wineFunction(src, name) {
    const m = new RegExp("^\\w[\\w \\t*]*\\b" + name + "\\(", "m").exec(src);
    return src.slice(m.index, indexOf(src, "\n}", m.index + m[0].length) + 2);
  }
  function asm(name) {
    const start = indexOf(cpu, "__ASM_GLOBAL_FUNC( " + name + ",");
    return cpu.slice(start, indexOf(cpu, '" )', start) + 3);
  }
  const gate = readText(join(wine, "dlls/win32u/win32syscalls.h"));
  const number = Number(/SYSCALL_ENTRY\( (0x\w+), NtUserCreateWindowEx,/.exec(gate)[1]);
  writeFileSync(
    join(work, "cpu.inc"),
    ["syscall_32to64", "unix_call_32to64", "BTCpuSimulate"].map((n) => asm(n)).join("\n"),
  );
  writeFileSync(
    join(work, "dispatch.inc"),
    wineFunction(syscall, "Wow64SystemServiceEx") +
      "\n" +
      wineFunction(header, "unicode_str_32to64") +
      "\n" +
      wineFunction(user, "wow64_NtUserCreateWindowEx"),
  );
  writeFileSync(
    join(work, "win32-service.h"),
    `#define CREATE_WINDOW_SERVICE ${number}
`,
  );
  const windowSource=readText(join(wine,"dlls/user32/win.c"));
  writeFileSync(join(work,"wine-relations32.inc"),["GetTopWindow","FindWindowW","FindWindowA"]
    .map(name=>wineFunction(windowSource,name)).join("\n"));
  const params = readText(join(wine, "dlls/user32/sysparams.c"));
  const ipHelper=readText(join(wine,"dlls/iphlpapi/iphlpapi_main.c"));
  // Keep Wine's address list ownership, sorting and pointer relocation.
  // The input records come from the process network adapter rather than NSI.
  writeFileSync(join(work,"wine-adapter-addresses.inc"),
    ipHelper.slice(indexOf(ipHelper,"static void address_entry_free("),
      indexOf(ipHelper,"static BOOL sockaddr_is_loopback("))
      // Match the size pass when the PE32 caller supplies a four-byte aligned buffer.
      .replace("ptr = (char *)(((UINT_PTR)ptr + align) & ~align);",
               "ptr = (char *)dst + ((ptr - (char *)dst + align) & ~align);")+
    wineFunction(ipHelper,"GetAdaptersAddresses").replace("DECLSPEC_HOTPATCH ",""));
  const networkParams=wineFunction(ipHelper,"GetNetworkParams");
  // The guest has a registry but no native DnsQueryConfig or IP statistics
  // provider. Snapshot its TCP/IP configuration once for both size and fill.
  writeFileSync(join(work,"wine-network-params.inc"),networkParams
    .replace("DWORD needed = sizeof(*info), dns_size, err;", "DWORD needed = sizeof(*info), count, err;")
    .replace("MIB_IPSTATS ip_stats;", "struct network_settings settings;")
    .replace(/    if \(get_dns_server_list\( NULL, NULL, NULL,[^\n]*\n[^\n]*/,
      "    count = read_settings(&settings);\n    if (count > 1) needed += (count - 1) * sizeof(IP_ADDR_STRING);")
    .replace("    get_dns_server_list( NULL, &info->DnsServerList, (IP_ADDR_STRING *)(info + 1), &dns_size );",
      "    copy_servers(info, &settings, count);")
    .replace(/    if \(!GetIpStatistics\( &ip_stats \)\)\n[^\n]*/, "    info->EnableRouting = settings.routing;"));
  writeFileSync(join(work, "wine-sysparams32.inc"), [
    "MonitorFromRect", "MonitorFromPoint", "MonitorFromWindow", "GetMonitorInfoW", "GetMonitorInfoA",
    "EnumDisplaySettingsW",
  ].map(name=>wineFunction(params,name)).join("\n\n"));
  const mmio = readText(join(wine, "dlls/winmm/mmio.c"));
  // Preserve Wine's OF_* access and sharing rules while resolving both
  // path widths in the guest filesystem, without a lossy ACP round-trip.
  const openFile=wineFunction(mmio,"create_file_OF");
  const openDos=openFile.slice(0,indexOf(openFile,"    if (mode & OF_CREATE)\n        return CreateFileA"))
    .replace("LPCSTR path, INT mode","const void *path, INT mode, BOOL wide")
    .replace("    char full_path[MAX_PATH];\n","")+
    "    return wide ? CreateFileW(path,access,sharing,NULL,creation,FILE_ATTRIBUTE_NORMAL,NULL) :\n"+
    "                  CreateFileA(path,access,sharing,NULL,creation,FILE_ATTRIBUTE_NORMAL,NULL);\n}";
  writeFileSync(
    join(work, "wine-mmio.inc"),
    [openDos,wineFunction(mmio,"MMIO_GrabNextBuffer"),
      wineFunction(mmio,"mmioRead").replace("LONG WINAPI mmioRead(", "static LONG read_mmio("),
      wineFunction(mmio,"mmioDescend"),wineFunction(mmio,"mmioAscend")].join("\n"),
  );
  const dialog = readText(join(wine, "dlls/user32/dialog.c"));
  const structs = dialog.slice(
    indexOf(dialog, "#define DIALOG_CLASS_ATOM"),
    indexOf(dialog, "  /* Radio button group */"),
  );
  writeFileSync(
    join(work, "wine-dialog.inc"),
    structs +
      "\n" +
      ["DIALOG_GetControl32", "DIALOG_ParseTemplate32", "CreateDialogParamA", "CreateDialogIndirectParamA",
       "CreateDialogParamW","CreateDialogIndirectParamW"]
        .map((n) => wineFunction(dialog, n))
        .join("\n"),
  );
  writeFileSync(join(work, "wine-dialog-controls.inc"), wineFunction(dialog, "DIALOG_CreateControls32"));
  writeFileSync(join(work, "wine-end-dialog.inc"), wineFunction(dialog, "EndDialog"));
  writeFileSync(
    join(work, "wine-pos-changed.inc"),
    wineFunction(readText(join(wine, "dlls/win32u/defwnd.c")), "handle_window_pos_changed"),
  );
  writeFileSync(
    join(work, "wine-is-zoomed.inc"),
    ["IsZoomed","IsIconic","BringWindowToTop"].map(name=>
      wineFunction(readText(join(wine, "dlls/user32/win.c")),name)).join("\n"),
  );
  const win = readText(join(wine, "dlls/win32u/window.c"));
  writeFileSync(
    join(work, "wine-window-pos.inc"),
    wineFunction(win, "NtUserSetWindowPos") + "\n" + wineFunction(win, "NtUserMoveWindow"),
  );
  writeFileSync(join(work,"wine-version32.inc"),
    wineFunction(readText(join(wine,"dlls/ntdll/version.c")),"VerSetConditionMask")
      .replace("WINAPI VerSetConditionMask(", "WINAPI PortVerSetConditionMask("));
  writeFileSync(join(work,"wine-memory32.inc"),
    wineFunction(readText(join(wine,"dlls/kernel32/heap.c")),"GlobalMemoryStatus")
      .replace("WINAPI GlobalMemoryStatus(", "WINAPI PortGlobalMemoryStatus(")
      .replace("RtlImageNtHeader( GetModuleHandleW(0) )", "main_nt_headers()"));
  const profileSource=readText(join(wine,"dlls/kernel32/profile.c"));
  writeFileSync(join(work,"wine-profile32.inc"),["GetPrivateProfileStringA","GetPrivateProfileIntA","WritePrivateProfileStringA"]
    .map(name=>wineFunction(profileSource,name).replace("DECLSPEC_HOTPATCH ","")).join("\n"));
  writeFileSync(join(work,"wine-modal32.inc"),["DIALOG_DoDialogBox","DialogBoxParamW","DialogBoxParamA",
    "DialogBoxIndirectParamAorW","DialogBoxIndirectParamA","DialogBoxIndirectParamW",
    "SendDlgItemMessageW","SetDlgItemTextW","GetDlgItemTextW"]
    .map(name=>wineFunction(dialog,name)).join("\n"));
  const internet=readText(join(wine,"dlls/wininet/internet.c"));
  const internetTypes=readText(join(wine,"dlls/wininet/internet.h"));
  const objects=indexOf(internetTypes,"    WH_HINIT = INTERNET_HANDLE_TYPE_INTERNET");
  const objectEnd=indexOf(internetTypes,"\n};",indexOf(internetTypes,"struct _object_header_t\n{"));
  writeFileSync(join(work,"wine-wininet-types.inc"),[
    internetTypes.slice(internetTypes.lastIndexOf("typedef enum",objects),objectEnd+3),
    internet.slice(indexOf(internet,"static object_header_t **handle_table;"),
        indexOf(internet,"static UINT_PTR handle_table_size;")+"static UINT_PTR handle_table_size;".length),
    ...internet.match(/^static ULONG \w*timeout = \d+;/gm),
  ].join("\n"));
  copyFileSync(join(wine,"include/wine/list.h"),join(work,"wine-list.h"));
  writeFileSync(join(work,"wine-wininet.inc"),[
    "alloc_object","WININET_AddRef","get_handle_object","invalidate_handle","WININET_Release",
    "InternetCloseHandle","set_status_callback","InternetSetStatusCallbackA","InternetSetStatusCallbackW",
    "INET_QueryOption","INET_SetOption","InternetQueryOptionA","InternetQueryOptionW","InternetReadFile",
  ].map(name=>wineFunction(internet,name)).join("\n"));
  const timers=readText(join(wine,"dlls/kernel32/sync.c"));
  writeFileSync(join(work,"wine-time32.inc"),[
    ...timers.match(/^#define MMSYSTIME_(?:MIN|MAX)INTERVAL .*$/gm),
    ...["timeGetDevCaps","timeBeginPeriod","timeEndPeriod"].map(name=>wineFunction(timers,name))
  ].join("\n"));
  writeFileSync(join(work,"wine-type32.inc"),
    wineFunction(readText(join(wine,"dlls/kernelbase/locale.c")),"GetStringTypeA")
      .replace("DECLSPEC_HOTPATCH GetStringTypeA","PortGetStringTypeA")
      .replace("strlen(src)", "lstrlenA(src)")
      .replace("get_lcid_codepage( locale, 0 )", "locale_codepage( locale )"));
  const waveform=readText(join(wine,"dlls/winmm/waveform.c"));
  writeFileSync(join(work,"wine-wave32.inc"),[
    wineFunction(readText(join(wine,"dlls/winmm/driver.c")),"DriverCallback"),
    wineFunction(readText(join(wine,"dlls/winmm/winmm.c")),"WINMM_CheckCallback"),
    ...["waveInPrepareHeader","waveInUnprepareHeader","waveOutPrepareHeader","waveOutUnprepareHeader"]
      .map(name=>wineFunction(waveform,name)
        .replace("WINMM_PrepareHeader((HWAVE)","prepare_wave_header("+Number(name.startsWith("waveOut"))+",TRUE, (HWAVE)")
        .replace("WINMM_UnprepareHeader((HWAVE)","prepare_wave_header("+Number(name.startsWith("waveOut"))+",FALSE, (HWAVE)")),
  ].join("\n"));
  const mmTime=readText(join(wine,"dlls/winmm/time.c"));
  const mmTimer=name=>wineFunction(mmTime,name)
    .replaceAll("timeGetTime()", "GetTickCount()")
    .replace("WakeConditionVariable(&TIME_cv);","");
  writeFileSync(join(work,"wine-mm-timer32.inc"),[
    mmTime.slice(indexOf(mmTime,"typedef struct tagWINE_TIMERENTRY"),
                 indexOf(mmTime,"static CRITICAL_SECTION TIME_cbcrst;")),
    mmTimer("TIME_MMSysTimeCallback"),
    mmTimer("timeSetEvent").replace("TIME_MMTimeStart();",
      "if (!start_timer_thread()) new_id = timers[i].wTimerID = 0;"),
    mmTimer("timeKillEvent").replace("timer->wTimerID = 0;",
      "timer->wTimerID = 0;\n    if (timer_wake) SetEvent(timer_wake);"),
  ].join("\n"));
  // Keep FLS values, lists and callbacks in the x86 address space. Running a
  // PE32 destructor on the native side would use the wrong calling convention.
  const winternl=readText(join(wine,"include/winternl.h"));
  const exceptions32=readText(join(wine,"dlls/ntdll/exception.c"));
  const listFunctions=["InsertHeadList","InsertTailList","RemoveEntryList"].map(name=>{
    const start=indexOf(winternl,"#define "+name+"(");
    return winternl.slice(start,indexOf(winternl,"\n",start));
  });
  writeFileSync(join(work,"wine-vectored32.inc"),[
    ...listFunctions,
    exceptions32.slice(indexOf(exceptions32,"typedef struct\n{\n    LIST_ENTRY"),
      indexOf(exceptions32,"static RTL_CRITICAL_SECTION vectored_handlers_section;")),
    "static RTL_CRITICAL_SECTION vectored_handlers_section = { .LockCount = -1 };",
    ...["add_vectored_handler","remove_vectored_handler","call_vectored_handler","call_vectored_handlers",
        "RtlAddVectoredExceptionHandler","RtlRemoveVectoredExceptionHandler",
        "RtlAddVectoredContinueHandler","RtlRemoveVectoredContinueHandler"].map(name=>
      wineFunction(name==="call_vectored_handler" ? exceptions32.slice(indexOf(exceptions32,"static inline LONG call_vectored_handler(")) : exceptions32,name)
        .replace("DECLSPEC_HOTPATCH ","").replace(" RtlAddVectored"," PortAddVectored")
        .replace(" RtlRemoveVectored"," PortRemoveVectored")
        .replace("call_vectored_handlers( EXCEPTION_RECORD","call_vectored_handlers( LIST_ENTRY *mark, EXCEPTION_RECORD")
        .replace("PLIST_ENTRY mark, entry;",name==="call_vectored_handlers" ? "PLIST_ENTRY entry;" : "PLIST_ENTRY mark, entry;")
        .replace("    mark = &vectored_exception_handlers;\n","")),
  ].join("\n\n"));
  const fls=readText(join(wine,"dlls/ntdll/thread.c"));
  const flsEnd="} TEB_FLS_DATA, *PTEB_FLS_DATA;";
  const wrapper=readText(join(wine,"dlls/kernelbase/thread.c"));
  writeFileSync(join(work,"wine-dynamic-tls32.inc"),
    ["TlsAlloc","TlsFree","TlsGetValue","TlsSetValue"].map(name=>
      wineFunction(wrapper,name).replace("DECLSPEC_HOTPATCH "+name+"(","Port"+name+"(")
        .replace("PEB * const peb","struct tls_peb32 * const peb")
        .replaceAll("NtCurrentTeb()","tls_teb()")
        .replace("NtSetInformationThread( GetCurrentThread(), ThreadZeroTlsCell, &index, sizeof(index) )",
                 "zero_tls_slot(index)")).join("\n\n"));
  writeFileSync(join(work,"wine-fls32.inc"),[
    winternl.slice(indexOf(winternl,"typedef struct _FLS_CALLBACK\n"),indexOf(winternl,flsEnd)+flsEnd.length),
    fls.slice(indexOf(fls,"static GLOBAL_FLS_DATA fls_data"),indexOf(fls,"static RTL_CRITICAL_SECTION fls_section;")),
    "static RTL_CRITICAL_SECTION fls_section = { .LockCount = -1 };",
    fls.slice(indexOf(fls,"#define MAX_FLS_DATA_COUNT"),indexOf(fls,"\n}",indexOf(fls,"void WINAPI DECLSPEC_HOTPATCH RtlProcessFlsData("))+2)
      .replaceAll("NtCurrentTeb()->FlsSlots","(*thread_fls_slots())")
      .replace("assert( index < fls_chunk_size( chunk_index ));",
               "if (index >= fls_chunk_size( chunk_index )) __builtin_trap();"),
    ...["FlsAlloc","FlsFree","FlsGetValue","FlsSetValue"].map(name=>
      wineFunction(wrapper,name).replace(" "+name+"("," Port"+name+"(")),
  ].join("\n\n"));
  // This guest has no out-of-process Windows Error Reporting service.
  // Wine accepts the callback registration without starting WerFault.
  const debug32=readText(join(wine,"dlls/kernelbase/debug.c")).replaceAll("/* DECLSPEC_HOTPATCH */ ","");
  writeFileSync(join(work,"wine-wer32.inc"),["WerRegisterRuntimeExceptionModule","WerUnregisterRuntimeExceptionModule"]
    .map(name=>wineFunction(debug32,name).replace(" "+name+"("," Port"+name+"(")).join("\n\n"));
  writeFileSync(join(work,"wine-stack32.inc"),
    wineFunction(readText(join(wine,"dlls/kernelbase/thread.c")),"SetThreadStackGuarantee")
      .replace("DECLSPEC_HOTPATCH SetThreadStackGuarantee","PortSetThreadStackGuarantee")
      .replaceAll("NtCurrentTeb()->GuaranteedStackBytes","(*(DWORD *)(__readfsdword(0x18)+0xf78))")
      .replace("NtCurrentTeb()->Tib.StackBase","__readfsdword(4)")
      .replace("NtCurrentTeb()->DeallocationStack","__readfsdword(0xe0c)"));
  const consoleSource=readText(join(wine,"dlls/kernelbase/console.c"));
  writeFileSync(join(work,"wine-console32.inc"),[
    consoleSource.slice(indexOf(consoleSource,"struct ctrl_handler\n{"),
                        indexOf(consoleSource,"static BOOL console_ioctl("))
      .replaceAll("RtlExitUserProcess(","ExitProcess("),
    wineFunction(consoleSource,"SetConsoleCtrlHandler")
      .replace("DECLSPEC_HOTPATCH SetConsoleCtrlHandler","PortSetConsoleCtrlHandler")
      .replace(/if \(add\) NtCurrentTeb\(\)->Peb->ProcessParameters->ConsoleFlags[\s\S]*?ret = TRUE;/,
               "ret = GuestConsoleIgnore( add );")
      .replaceAll("RtlAllocateHeap(","HeapAlloc(")
      .replaceAll("RtlFreeHeap(","HeapFree("),
  ].join("\n"));
  const kernelProcess=readText(join(wine,"dlls/kernelbase/process.c"));
  writeFileSync(join(work,"wine-environment32.inc"),[
    wineFunction(readText(join(wine,"dlls/ntdll/env.c")),"get_env_length")
      .replace("wcslen(end)","lstrlenW(end)"),
    wineFunction(kernelProcess,"GetEnvironmentStringsA")
      .replace("DECLSPEC_HOTPATCH GetEnvironmentStringsA","PortGetEnvironmentStringsA")
      .replace("RtlAcquirePebLock();","")
      .replace("env = NtCurrentTeb()->Peb->ProcessParameters->Environment;",
               "if (!(env = GetEnvironmentStringsW())) return NULL;")
      .replace("RtlReleasePebLock();","FreeEnvironmentStringsW( env );"),
  ].join("\n"));
  const seh=readText(join(wine,"dlls/ntdll/signal_i386.c"));
  const sehAsm=start=>{
    const at=indexOf(seh,start);
    return seh.slice(at,indexOf(seh,'" )',at)+3);
  };
  const sehFunction=name=>wineFunction(seh,name)
    .replace("NtCurrentTeb()->Tib.ExceptionList","exception_head()")
    .replace("frame = frame->Prev;", "frame = next_exception_frame(frame);")
    .replace("NtContinue( context, FALSE );","resume_context(context);");
  writeFileSync(join(work,"wine-seh32.inc"),[
    seh.slice(indexOf(seh,"/* Exception record for handling exceptions happening inside"),
              indexOf(seh,"extern DWORD EXC_CallHandler")),
    sehFunction("raise_handler"),sehFunction("unwind_handler"),
    sehFunction("call_seh_handlers"),
    sehFunction("__regs_RtlUnwind"),
    sehAsm("__ASM_GLOBAL_FUNC( EXC_CallHandler,"),
    sehAsm("__ASM_GLOBAL_FUNC(call_exception_handler,"),
    sehAsm("__ASM_STDCALL_FUNC( RtlCaptureContext,"),
    sehAsm("__ASM_STDCALL_FUNC( RtlUnwind,").replace("( RtlUnwind,","( PortRtlUnwind,"),
    sehAsm("__ASM_STDCALL_FUNC( RtlRaiseException,").replace("( RtlRaiseException,","( PortRtlRaiseException,"),
    wineFunction(readText(join(wine,"dlls/kernelbase/debug.c")),"RaiseException")
      .replace("DECLSPEC_HOTPATCH RaiseException","PortRaiseException")
      .replace("= RaiseException;","= PortRaiseException;")
      .replace("RtlRaiseException( &record );","PortRtlRaiseException( &record );")
      .replace("memcpy( record.ExceptionInformation, args, count * sizeof(*args) );",
               "__movsd( record.ExceptionInformation, args, count );"),
  ].join("\n"));
  const sync=readText(join(wine,"dlls/ntdll/sync.c"));
  const kernelSync=readText(join(wine,"dlls/kernelbase/sync.c"));
  writeFileSync(join(work,"wine-waitable-timer32.inc"),[
    ...["CreateWaitableTimerExA","CreateWaitableTimerA"].map(name=>
      wineFunction(timers,name).replaceAll("CreateWaitableTimerExA(","PortCreateWaitableTimerExA(")
        .replace("WINAPI CreateWaitableTimerA(","WINAPI PortCreateWaitableTimerA(")),
    ...["CreateWaitableTimerW","SetWaitableTimerEx"].map(name=>
      wineFunction(kernelSync,name).replace("DECLSPEC_HOTPATCH "+name,"Port"+name)),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-once32.inc"),[
    adaptRunOnce(["RtlRunOnceBeginInitialize","RtlRunOnceComplete"].map(name=>wineFunction(sync,name)).join("\n")),
    wineFunction(sync,"RtlRunOnceExecuteOnce"),
    ...["InitOnceBeginInitialize","InitOnceComplete","InitOnceExecuteOnce"].map(name=>
      wineFunction(kernelSync,name).replace("DECLSPEC_HOTPATCH "+name,"Port"+name)),
  ].join("\n\n"));
  writeFileSync(join(work,"wine-slist32.inc"),[
    "InitializeSListHead","QueryDepthSList","InterlockedFlushSList",
    "InterlockedPushEntrySList","InterlockedPopEntrySList","InterlockedPushListSListEx",
  ].map(name=>wineFunction(sync,"Rtl"+name).replace("WINAPI Rtl"+name,"WINAPI Port"+name)).join("\n"));
  writeFileSync(join(work,"wine-critical32.inc"),["RtlTryEnterCriticalSection",
    "RtlEnterCriticalSection","RtlLeaveCriticalSection"].map(name=>wineFunction(sync,name)).join("\n"));
  const combase=readText(join(wine,"dlls/combase/combase.c"));
  writeApartmentSources(work,combase);
  const roapi=readText(join(wine,"dlls/combase/roapi.c"));
  writeAgileReference(work,roapi);
  writeFileSync(join(work,"wine-ro-init32.inc"),["RoInitialize","RoUninitialize"]
    .map(name=>wineFunction(roapi,name)).join("\n"));
  const ro={RoInitialize:1,RoUninitialize:0,RoGetAgileReference:4,RoGetApartmentIdentifier:1,
    RoGetActivationFactory:3,RoActivateInstance:2,RoRegisterActivationFactories:4,RoRevokeActivationFactories:1};
  writeComData(wine,work,combase);
  copyFileSync(join(wine,"include/wine/list.h"),join(work,"wine-list.h"));
  writeFileSync(join(work,"wine-ole32.inc"),[
    wineFunction(combase,"init_multi_qi"),wineFunction(combase,"return_multi_qi"),
    wineFunction(combase,"CoGetClassObject").replace("DECLSPEC_HOTPATCH ","").replace("COSERVERINFO *server_info","void *server_info"),
    ...["CoCreateInstanceEx","CoCreateInstance"].map(name=>wineFunction(combase,name).replace("DECLSPEC_HOTPATCH ","")),
  ].join("\n"));
  writeErrorInfo(wine,work);
  const activation={ ...stringExports,...monikerExports,CreateBindCtx:2,CoCreateFreeThreadedMarshaler:2,
    CoTaskMemAlloc:1, CoTaskMemRealloc:2, CoTaskMemFree:1, CoGetMalloc:2,
    CreateStreamOnHGlobal:3, GetHGlobalFromStream:2,
    StringFromGUID2:3, StringFromCLSID:2, CLSIDFromString:2, IIDFromString:2,
    PropVariantClear:1, PropVariantCopy:2, FreePropVariantArray:2,
    CreateErrorInfo:1, GetErrorInfo:2, SetErrorInfo:2,
    OleInitialize:1, OleUninitialize:0, OleGetClipboard:1, ReleaseStgMedium:1,
    RegisterDragDrop:2, RevokeDragDrop:1,
    CoInitialize:1, CoInitializeEx:2, CoUninitialize:0, CoGetApartmentType:2,
    CoGetContextToken:1, CoGetObjectContext:2, CoWaitForMultipleHandles:5,
    CoRegisterInitializeSpy:2, CoRevokeInitializeSpy:2, CoRegisterMessageFilter:2,
    CoGetCallContext:2, CoSwitchCallContext:2, CoCancelCall:2,
    CoEnableCallCancellation:1, CoDisableCallCancellation:1, CoImpersonateClient:0, CoRevertToSelf:0,
    CoIncrementMTAUsage:1, CoDecrementMTAUsage:1,
    CoCreateInstance:5, CoCreateInstanceEx:6, CoGetClassObject:5,
    CoGetTreatAsClass:2, CoRegisterClassObject:5, CoRevokeClassObject:1,
    StgCreateDocfile:4, StgOpenStorage:6, StgCreateStorageEx:8, StgOpenStorageEx:8,
    StgCreateDocfileOnILockBytes:4, StgOpenStorageOnILockBytes:6, StgIsStorageFile:1, StgIsStorageILockBytes:1,
    CreateILockBytesOnHGlobal:3, GetHGlobalFromILockBytes:2, OleConvertOLESTREAMToIStorage:3 };
  writeNtdll32(wine,work,wineFunction);
  // Retain Wine's PE thunk lookup and failure callbacks. Module handles,
  // exported code and the IAT all belong to the 32-bit loader.
  const delay=wineFunction(readText(join(wine,"dlls/ntdll/loader.c")),"LdrResolveDelayLoadedAPI");
  const load=indexOf(delay,"        if (!RtlCreateUnicodeStringFromAsciiz");
  const lookup=indexOf(delay,"    if (!nts)",load);
  writeFileSync(join(work,"wine-delay32.inc"),[
    readText(join(wine,"include/delayloadhandler.h")),
    delay.slice(0,load).replace("LdrResolveDelayLoadedAPI(","PortResolveDelayLoadedAPI(")
      .replace("    UNICODE_STRING mod;\n",""),
    "        if (!(*phmod = PortLoadLibraryA(name))) { nts = STATUS_DLL_NOT_FOUND; goto fail; }\n    }\n",
    "    BOOL ordinal = IMAGE_SNAP_BY_ORDINAL(pINT[id].u1.Ordinal);",
    "    fp = PortGetProcAddress(*phmod, ordinal ? MAKEINTRESOURCEA(pINT[id].u1.Ordinal) :",
    "        (const char *)((IMAGE_IMPORT_BY_NAME *)get_rva(base,pINT[id].u1.AddressOfData))->Name);",
    "    nts = fp ? 0 : (ordinal ? STATUS_ORDINAL_NOT_FOUND : STATUS_ENTRYPOINT_NOT_FOUND);",
    delay.slice(lookup).replace("    delayinfo.TargetModuleBase =",
      "    if (delayinfo.TargetApiDescriptor.ImportDescribedByName)\n"+
      "        delayinfo.TargetApiDescriptor.Description.Name = (const char *)((IMAGE_IMPORT_BY_NAME *)get_rva(base,pINT[id].u1.AddressOfData))->Name;\n"+
      "    delayinfo.TargetModuleBase =")
      .replace("        return dllhook(4, &delayinfo);","        return dllhook(4, &delayinfo);\n    if (!syshook) return NULL;"),
    wineFunction(readText(join(wine,"dlls/kernelbase/loader.c")),"DelayLoadFailureHook")
      .replace("DECLSPEC_HOTPATCH DelayLoadFailureHook","PortDelayLoadFailureHook")
      .replace("RaiseException(","PortRaiseException("),
  ].join("\n"));
  const threadpool={
    InitializeConditionVariable:1, SleepConditionVariableCS:3, SleepConditionVariableSRW:4,
    WakeConditionVariable:1, WakeAllConditionVariable:1,
    CreateThreadpool:1, CloseThreadpool:1, SetThreadpoolThreadMaximum:2, SetThreadpoolThreadMinimum:2,
    CreateThreadpoolTimer:3, CloseThreadpoolTimer:1, SetThreadpoolTimer:4, SetThreadpoolTimerEx:4,
    WaitForThreadpoolTimerCallbacks:2, TrySubmitThreadpoolCallback:3, QueueUserWorkItem:3,
    CreateThreadpoolWork:3, SubmitThreadpoolWork:1, WaitForThreadpoolWorkCallbacks:2, CloseThreadpoolWork:1,
    CreateThreadpoolWait:3, SetThreadpoolWait:3, SetThreadpoolWaitEx:4, WaitForThreadpoolWaitCallbacks:2,
    CloseThreadpoolWait:1, CallbackMayRunLong:1, FreeLibraryWhenCallbackReturns:2,
    CreateThreadpoolCleanupGroup:0, CloseThreadpoolCleanupGroup:1, CloseThreadpoolCleanupGroupMembers:3,
    CreateTimerQueue:0, DeleteTimerQueue:1, DeleteTimerQueueEx:2, CreateTimerQueueTimer:7,
    ChangeTimerQueueTimer:4, DeleteTimerQueueTimer:3, RegisterWaitForSingleObject:6,
    UnregisterWait:1, UnregisterWaitEx:2,
  };
  writeFileSync(join(work,"wine-cv32.inc"),["RtlSleepConditionVariableSRW","RtlSleepConditionVariableCS",
    "RtlWakeConditionVariable","RtlWakeAllConditionVariable"].map(n=>wineFunction(sync,n)).join("\n"));
  // The storage implementation imports NTDLL and KERNEL32. Generate the
  // import libraries up front, independently of service numbering.
  const context={InitializeContext2:6,InitializeContext:4,CopyContext:3,
    LocateXStateFeature:3,SetXStateFeaturesMask:3,GetXStateFeaturesMask:2};
  const memory=readText(join(wine,"dlls/kernelbase/memory.c"));
  const i386=memory.slice(indexOf(memory,"#elif defined(__i386__)",indexOf(memory,"BOOL WINAPI InitializeContext2(")));
  writeFileSync(join(work,"wine-context32.inc"),Object.keys(context).map(name=>
    wineFunction(name.includes("XState") ? i386 : memory,name)).join("\n"));
  const ports={kernel32:{...kernel,...threadpool,...memoryForwards,...context,RtlCaptureContext:1},
    ole32:activation,ntdll:rtl32,gdi32:{...gdiPorts,GetCharWidthW:4},advapi32:registryPorts};
  // Direct loads need a PE32 KernelBase identity, including GetProcAddress
  // on that handle. Forward the Wine contract to the same ABI adapters used
  // by API sets without importing the host's SysWOW64 implementation.
  const baseSpec=wineSpec(join(wine,"dlls"),"kernelbase",true);
  const k32={...services.kernel32,...ports.kernel32};
  const advapi={...services.advapi32,...ports.advapi32};
  ports.kernelbase=Object.fromEntries(Object.entries({...advapi,...k32}).filter(([n])=>baseSpec.has(n)));
  for (const [dll,symbols] of Object.entries(services)) {
    const imports = Object.entries({...symbols,...ports[dll]}).map(([n, k]) =>
      n.startsWith("Display") ? n : `${n}@${k * 4}`,
    );
    writeFileSync(
      join(work, "i386.def"),
      `LIBRARY ${dll}.dll
EXPORTS
` + imports.join("\n"),
    );
    runZig("dlltool", "-m", "i386", "-k", "-d", "i386.def", "-l", "i386-" + dll + ".lib");
  }
  const cc = ["-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-iquote", "."];
  const privateServices = [];
  const {gates}=builtinGateLayout();
  for (const [dll, symbols] of [...Object.entries(services), [null, privateGui]]) {
    const lines = [".text"];
    const defs = [];
    const internal = dll === "kernel32" ? privateKernel : dll === "gdi32" ? privateGdi : {};
    const forwardOnly=dll==="psapi" || dll==="shfolder";
    for (const [name, count] of Object.entries(forwardOnly ? {} : {...symbols, ...internal})) {
      const cdecl = dll === null || name.startsWith("Display");
      const symbol = "_" + name + (cdecl ? "" : "@" + String(count * 4));
      const leaf = dll === "kernel32" && Object.hasOwn(wow64LeafGates,name) && wow64LeafGates[name];
      const [service, arg, value] = directCalls[dll ?? "private"]?.[name] ?? [];
      lines.push(`.globl ${symbol}`,symbol+":");
      const finish = cdecl || !count ? "ret" : `ret $${count * 4}`;
      if (leaf || service) {
        const gate = gates.indexOf(service ?? leaf[0]);
        if (gate < 0 || count>5 || (leaf && leaf[1]!==count)) throw Error("Mismatched WoW64 gate for "+name);
        if (arg) lines.push(`cmpl $${value},${arg*4}(%esp)`, "jne 1f");
        // The gate offset is also the number of bytes popped by its RET.
        const cleanup=cdecl ? 0 : count*4;
        lines.push(`movl $${gate},%eax`, "movl %fs:0xc0,%edx", `addl $${24+cleanup},%edx`, "jmp *%edx");
        if (arg) lines.push("1:");
      }
      if ((!leaf && !service) || arg) {
        lines.push("leal 4(%esp),%eax", "pushl %eax", `pushl $${privateServices.length}`,
          "pushl $0", "pushl $1", "movl %fs:0xc0,%edx", "addl $12,%edx", "call *%edx", finish);
        privateServices.push(name);
      }
      if (!(name in internal)) defs.push(cdecl ? name : name + "=_" + name + "@" + String(count * 4));
    }
    writeFileSync(join(work, "stubs.s"), lines.join("\n") + "\n");
    if (dll === null) {
      runZig("cc", "-target", "x86-windows-gnu", "-c", "stubs.s", "-o", "guest-gui-32.obj");
      continue;
    }
    runZig("cc", "-target", "x86-windows-gnu", "-c", "stubs.s", "-o", "stubs.obj");
    if (dll==="psapi") {
      const forwards=readText(join(gui,"psapi.def")).split("EXPORTS\n")[1];
      defs.push(forwards.replaceAll("=kernelbase.","=kernel32."));
    }
    if (dll==="shfolder") defs.push(...Object.keys(symbols).map(n=>n+"=shell32."+n));
    if (dll==="kernelbase")
      for (const n of Object.keys(ports.kernelbase)) defs.push(n+"="+(n in k32 ? "kernel32." : "advapi32.")+n);
    const port=ports[dll] ?? {};
    let extra = [];
    if (dll === "kernel32") {
      runZig(
        "cc",
        "-target",
        "x86-windows-gnu",
        "-O2",
        "-ffreestanding",
        "-fno-builtin",
        "-iquote", ".",
        "-c",
        join(here, "kernel32.c"),
        "-o",
        "kernel32-32.obj",
      );
      // Some contracts (notably process/thread APIs) combine functions
      // provided by Kernel32 and Advapi32 in the 32-bit guest. Mirror the
      // KernelBase surface without creating an eager dependency cycle.
      for (const n of Object.keys(advapi))
        if (baseSpec.has(n) && !(n in symbols) && !(n in port)) defs.push(n+"=advapi32."+n);
      defs.push(...Object.entries(kernel).map(([n, k]) => `${n}=_Port${n}@${k * 4}`));
      defs.push(...Object.keys(memoryForwards).map(name=>name+"=ntdll."+name));
      defs.push("RtlCaptureStackBackTrace=ntdll.RtlCaptureStackBackTrace");
      defs.push("RtlCaptureContext=_RtlCaptureContext@4","RtlRaiseException=_PortRtlRaiseException@4");
      runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
        "-idirafter",join(wine,"include"),"-iquote",join(wine,"libs/compiler-rt/lib/builtins"),
        "-iquote",".","-c",join(gui,"kernelbase-threadpool-timer.c"),"-o","pool32.obj");
      defs.push(...Object.entries(threadpool).map(([n,k])=>n+"=_"+n+"@"+k*4));
      runZig("cc","-target","x86-windows-gnu",...cc,"-I",join(wine,"include"),
        "-c",join(here,"context.c"),"-o","kernel-context32.obj");
      defs.push(...Object.entries(context).map(([n,k])=>n+"=_"+n+"@"+k*4));
      extra = ["kernel32-32.obj","pool32.obj","kernel-context32.obj","i386-ntdll.lib"];
    } else if (dll==="gdi32") {
      // Construct LOGFONT in the guest and cross the ABI only for the
      // existing CreateFontIndirect call, just like the native GDI port.
      const text=readText(join(wine,"dlls/gdi32/text.c"));
      writeFileSync(join(work,"wine-font32.c"),[readText(join(here,"font-enumeration.h")),
        ...["CreateFontA","CreateFontW","GetTextExtentPointA","GetTextExtentPointW"]
          .map(n=>wineFunction(text,n).replaceAll("ARRAY_SIZE","ARRAYSIZE")),
        "#define ERR(...) ((void)0)", "#define TRACE(...) ((void)0)", '#include "gdi-metafile-enum.h"',
      ].join("\n"));
      runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
        "-D_GDI32_","-include","windows.h","-iquote",gui,"-iquote",".","-c","wine-font32.c","-o","font32.obj");
      defs.push(...Object.entries(gdiPorts).map(([n,k])=>n+"=_"+n+"@"+k*4));
      // As in Wine's gdi32.spec, both names share the same integer width implementation.
      defs.push("GetCharWidthW=_GetCharWidth32W@16");
      extra=["font32.obj","i386-kernel32.lib"];
    } else if (dll==="advapi32") {
      const registry=readText(join(wine,"dlls/kernelbase/registry.c"));
      const legacy=readText(join(wine,"dlls/advapi32/registry.c"));
      writeFileSync(join(work,"wine-registry32.inc"),Object.keys(registryPorts).map(name=>{
        if (name==="RegDeleteTreeW") return guestDeleteTree(wineFunction(registry,name));
        const body=wineFunction(name.startsWith("RegSetKeyValue") ? registry : legacy,name);
        return name==="RegSetValueA" ? body.replace("strlen(data)","lstrlenA(data)") : body;
      }).join("\n"));
      runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(here,"registry.c"),"-o","registry32.obj");
      defs.push(...Object.entries(registryPorts).map(([n,k])=>n+"=_"+n+"@"+k*4));
      extra=["registry32.obj","i386-kernel32.lib"];
    } else if (dll==="ntdll") {
      runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
        "-fno-omit-frame-pointer","-iquote",".","-c",join(here,"ntdll.c"),"-o","ntdll-32.obj");
      defs.push(...Object.entries(rtl32).map(([n,k])=>n+"=_"+n+"@"+k*4),
        ...Object.entries(rtl32Forwards).map(([n,target])=>n+"=kernel32."+target),
        ...Object.keys(services.ntdll).filter(n=>n.startsWith("Nt")).map(n=>"Zw"+n.slice(2)+"=ntdll."+n));
      defs.push("DbgPrint","DbgPrintEx");
      runZig("cc","-target","x86-windows-gnu",...cc,"-I",join(wine,"include"),"-DEXECUTE_NTDLL",
        "-c",join(here,"context.c"),"-o","ntdll-context32.obj");
      extra=["ntdll-32.obj","ntdll-context32.obj",buildDebugPrint(zig,wine,work,true),"i386-kernel32.lib"];
    } else if (dll==="ole32") {
      writeReleaseMedium(wine,work);
      writeCompoundStorage(wine,work);
      writeMonikers(wine,work);
      writeOleConversion(wine,work);
      writeFreeThreadedMarshaler(readText(join(wine,"dlls/combase/marshal.c")),work);
      const storage=[];
      for (const source of ["lockbytes","compound-storage","compound-storage-stream","compound-storage-crt","compound-storage-file","free-threaded-marshaler",...monikerSources]) {
        const obj=source+"32.obj";
        const stg=join(here,"../winrt");
        runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
          "-mno-stack-arg-probe","-ffunction-sections","-fdata-sections","-idirafter",join(wine,"include"),
          "-iquote",".","-iquote",join(wine,"dlls/ole32"),"-iquote",join(wine,"libs/compiler-rt/lib/builtins"),
          "-iquote",stg,"-c",join(stg,source+".c"),"-o",obj);
        storage.push(obj);
      }
      for (const file of ["com-data","../winrt/hglobal-stream"]) {
        const obj=file.split("/").at(-1)+"32.obj";
        runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
          "-iquote",".","-c",join(here,file+".c"),"-o",obj);
      }
      runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
        "-iquote",".","-c",join(here,"../winrt/release-medium.c"),"-o","release-medium32.obj");
      runZig("cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
        "-iquote",".","-c",join(here,"ole32.c"),"-o","ole32-32.obj");
      defs.push(...Object.entries(activation).map(([n,k])=>n+"=_"+n+"@"+k*4));
      // Keep the public Ro* names on COMBASE. These internal entries
      // share OLE32's apartment state and per-apartment object identity.
      defs.push(...Object.entries(ro).map(([n,k])=>"Execute"+n+"=_"+n+"@"+k*4));
      extra=["ole32-32.obj",...storage,"i386-ntdll.lib","release-medium32.obj","com-data32.obj","hglobal-stream32.obj","i386-kernel32.lib","i386-advapi32.lib","i386-rpcrt4.lib"];
    }
    writeFileSync(
      join(work, "thunks.def"),
      `LIBRARY ${dll}.dll
EXPORTS
` +
        defs.join("\n") +
        "\n",
    );
    runZig(
      "lld-link",
      "/dll",
      "/noentry",
      "/machine:x86",
      "/nodefaultlib",
      "/safeseh:no",
      `/base:0x${(0x64000000 + indexOf(Object.keys(services), dll) * 0x100000).toString(16)}`,
      "/def:thunks.def",
      "/implib:unused.lib",
      "/out:" + String(join(out, "i386-" + dll + ".dll")),
      "stubs.obj",
      ...extra,
    );
  }
  writeFileSync(join(work, "private-services.inc"), privateServices.map((n) => "svc_" + n).join(", "));
  runZig("cc", "-target", "x86_64-windows-gnu", ...cc, "-c", join(here, "host.c"), "-o", "wow64.obj");
  runZig(
    "lld-link",
    "/machine:x64",
    "/subsystem:console",
    "/entry:start",
    "/fixed",
    "/base:0x68000000",
    "/nodefaultlib",
    "/out:" + String(join(out, "wow64host.exe")),
    "wow64.obj",
    "gdi32.lib",
    "advapi32.lib",
    "guest-gui.obj",
    "kernel32.lib",
    "ntdll.lib",
    "kernelbase.lib",
  );
  writeFileSync(join(work,"wine-message32.inc"),
    wineFunction(readText(join(wine,"dlls/user32/message.c")),"InSendMessage"));
  writeFileSync(join(work,"wine-control-classes32.inc"),
    wineFunction(readText(join(wine,"dlls/user32/class.c")),"is_comctl32_class"));
  runZig("cc", "-target", "x86-windows-gnu", ...cc, "-iquote", join(wine,"libs/compiler-rt/lib/builtins"), "-c", join(gui, "user32.c"), "-o", "user32-32.obj");
  runZig("cc", "-target", "x86-windows-gnu", ...cc, "-c", join(here, "window.c"), "-o", "window.obj");
  writeFileSync(join(work,"wine-shell32.inc"),
    wineFunction(readText(join(wine,"dlls/shcore/main.c")),"CommandLineToArgvW") +
    wineFunction(readText(join(wine,"dlls/shell32/shellole.c")),"DragAcceptFiles"));
  buildCrt32(wine,work,out,runZig,wineFunction);
  writePageFaultFrame(wine,work);
  runZig("cc","-target","x86-windows-gnu",...cc,"-idirafter",join(wine,"include"),
    "-c",join(gui,"crypt32.c"),"-o","crypt32-i386.obj");
  runZig("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x68500000",
    "/def:"+join(gui,"crypt32.def"),"/implib:i386-crypt32.lib","/out:"+join(out,"i386-crypt32.dll"),
    "crypt32-i386.obj","guest-gui-32.obj","i386-kernel32.lib","i386-ntdll.lib","i386-msvcrt.lib");
  buildOleaut32I386(runZig,wine,work,out);
  const {socketOrdinals,winsock}=prepareWinsock(wine,work,false);
  const sharedOrdinals = dll => new Map(Array.from(
    readText(join(gui, dll + ".def")).matchAll(/^(\w+) (@\d+)$/gm),
    ([, name, ordinal]) => [name, " " + ordinal],
  ));
  const ordinals = new Map([["shell32",sharedOrdinals("shell32")],["dsound",sharedOrdinals("dsound")],["ws2_32",socketOrdinals]]);
  const userImports={...userExports,IsWindowInDestroy:1,CallWindowProcW:5,GetCursorPos:1,GetForegroundWindow:0,GetFocus:0,GetSystemMetrics:1,
    FillRect:3,FrameRect:3,BeginPaint:2,EndPaint:2,InvalidateRect:3,DefWindowProcW:4,RegisterClassW:1,CreateWindowExW:12,
    SetRect:5,SetRectEmpty:1,CopyRect:2,IsRectEmpty:1,EqualRect:2,PtInRect:3,InflateRect:3,
    IntersectRect:3,SubtractRect:3,UnionRect:3,OffsetRect:3};
  writeFileSync(join(work,"graphics-user32.def"),"LIBRARY user32.dll\nEXPORTS\n"+
    Object.entries(userImports).map(([name,n])=>name+"@"+n*4).join("\n")+"\n");
  runZig("dlltool","-m","i386","-k","-d","graphics-user32.def","-l","graphics-user32.lib");
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(gui,"uxtheme.c"),"-o","uxtheme32.obj");
  runZig("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x67d00000",
    "/def:"+join(gui,"uxtheme.def"),"/implib:i386-uxtheme.lib","/out:"+join(out,"i386-uxtheme.dll"),
    "uxtheme32.obj","graphics-user32.lib","i386-advapi32.lib","i386-kernel32.lib","i386-gdi32.lib","i386-msvcrt.lib");
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(gui,"dwmapi.c"),"-o","dwmapi32.obj");
  runZig("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x67f00000",
    "/def:"+join(gui,"dwmapi.def"),"/implib:i386-dwmapi.lib","/out:"+join(out,"i386-dwmapi.dll"),
    "dwmapi32.obj","guest-gui-32.obj","i386-advapi32.lib","i386-kernel32.lib");
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(gui,"wintrust.c"),"-o","wintrust32.obj");
  runZig("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x67700000",
    "/def:"+join(gui,"wintrust.def"),"/implib:i386-wintrust.lib","/out:"+join(out,"i386-wintrust.dll"),
    "wintrust32.obj","i386-kernel32.lib");
  runZig("cc","-target","x86-windows-gnu",...cc,"-idirafter",join(wine,"include"),
    "-c",join(gui,"gdiplus.c"),"-o","gdiplus32.obj");
  runZig("lld-link","/machine:x86","/dll","/entry:DllMain","/nodefaultlib","/safeseh:no","/base:0x66900000",
    "/def:"+join(gui,"gdiplus.def"),"/implib:i386-gdiplus.lib","/out:"+join(out,"i386-gdiplus.dll"),
    "gdiplus32.obj","guest-gui-32.obj","i386-kernel32.lib","i386-gdi32.lib","graphics-user32.lib","i386-msvcrt.lib",
    ...buildPngReader(wine,work,runZig,"x86"));
  runZig("cc","-target","x86-windows-gnu",...cc,"-idirafter",join(wine,"include"),
    "-c",join(gui,"imm32.c"),"-o","imm32-32.obj");
  runZig("lld-link","/machine:x86","/dll","/entry:DllMain","/nodefaultlib","/safeseh:no","/base:0x67e00000",
    "/def:"+join(gui,"imm32.def"),"/implib:i386-imm32.lib","/out:"+join(out,"i386-imm32.dll"),
    "imm32-32.obj","guest-gui-32.obj","graphics-user32.lib","i386-kernel32.lib","i386-advapi32.lib","i386-msvcrt.lib");
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(gui,"msctf.c"),"-o","msctf32.obj");
  runZig("lld-link","/machine:x86","/dll","/entry:DllMain","/nodefaultlib","/safeseh:no","/base:0x67400000",
    "/def:"+join(gui,"msctf.def"),"/implib:i386-msctf.lib","/out:"+join(out,"i386-msctf.dll"),
    "msctf32.obj","guest-gui-32.obj","i386-oleaut32.lib","graphics-user32.lib","i386-advapi32.lib","i386-kernel32.lib","i386-ntdll.lib","i386-msvcrt.lib");
  // COMBASE and OLE32 must share apartment state and task-memory ownership.
  const comSpec=wineSpec(join(wine,"dlls"),"combase",true);
  const forwarded=Object.keys({...services.ole32,...activation}).filter(n=>comSpec.has(n));
  writeIidHash(wine,work);
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(here,"../winrt/parameterized-iid.c"),"-o","parameterized-iid32.obj");
  writeFileSync(join(work,"combase32.def"),"LIBRARY combase.dll\nEXPORTS\n"+
    [...forwarded.map(n=>n+"=ole32."+n),...Object.keys(ro).map(n=>n+"=ole32.Execute"+n),
      ...Object.entries(parameterizedIidExports).map(([n,k])=>n+"=_"+n+"@"+k*4)].join("\n")+"\n");
  runZig("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x67c00000",
    "/def:combase32.def","/implib:i386-combase.lib","/out:"+join(out,"i386-combase.dll"),
    "parameterized-iid32.obj","i386-kernel32.lib");
  writeFileSync(join(work,"shcore-combase32.def"),"LIBRARY combase.dll\nEXPORTS\nRoGetAgileReference@16\n");
  runZig("dlltool","-m","i386","-k","-d","shcore-combase32.def","-l","shcore-combase32.lib");
  runZig("cc","-target","x86-windows-gnu",...cc,"-fno-strict-aliasing","-c",join(gui,"shcore.c"),"-o","shcore32.obj");
  runZig("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x68400000",
    "/def:"+join(gui,"shcore.def"),"/implib:i386-shcore.lib","/out:"+join(out,"i386-shcore.dll"),
    "shcore32.obj","guest-gui-32.obj","graphics-user32.lib","i386-kernel32.lib","i386-advapi32.lib",
    "i386-msvcrt.lib","i386-ole32.lib","shcore-combase32.lib");
  // Use the same Wine MIME sniffers, HKCR lookup, and allocator as on x64.
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(gui,"urlmon.c"),"-o","urlmon32.obj");
  for (const part of ["uri","security"])
    runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(gui,"urlmon-"+part+".c"),"-o","urlmon32-"+part+".obj");
  runZig("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x67b00000",
    "/export:FindMimeFromData=_FindMimeFromData@32,@2","/implib:i386-urlmon.lib",
    "/export:CreateUri=_CreateUri@16,@1","/export:CreateIUriBuilder=_CreateIUriBuilder@16,@3",
    "/export:CoInternetCreateSecurityManager=_CoInternetCreateSecurityManager@12,@12",
    "/out:"+join(out,"i386-urlmon.dll"),"urlmon32.obj","urlmon32-uri.obj","urlmon32-security.obj",
    "guest-gui-32.obj","i386-kernel32.lib","i386-ole32.lib","i386-advapi32.lib",
    "i386-oleaut32.lib","i386-ntdll.lib","i386-msvcrt.lib");
  buildUiautomationcoreI386(wine,work,out,wineFunction,runZig);
  // Subclass callbacks and the original WNDPROC must run in the guest ABI.
  const subclass=join(here,"../comctl32-subclass");
  buildImageList32(wine,work,subclass,runZig,cc);
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(subclass,"subclass.c"),"-o","subclass32.obj");
  runZig("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x67500000",
    "/def:comctl32-32.def","/implib:comctl32-export.lib","/out:"+join(out,"i386-comctl32.dll"),
    "subclass32.obj","imagelist32.obj","graphics-user32.lib","i386-kernel32.lib","i386-gdi32.lib","i386-msvcrt.lib");
  // Windows netapi32 forwards buffer exports to netutils and dynamically
  // resolves workstation queries from wkscli. Wine owns the latter in netapi32.
  const netutils = readText(join(wine, "dlls/netutils/main.c"));
  const netBuffers = { NetApiBufferAllocate:2, NetApiBufferReallocate:3, NetApiBufferSize:2, NetApiBufferFree:1 };
  writeFileSync(join(work, "wine-netutils.inc"), Object.keys(netBuffers).map(n=>wineFunction(netutils,n)).join("\n"));
  const netapi = readText(join(wine, "dlls/netapi32/netapi32.c"));
  writeFileSync(join(work, "wine-netapi-local.inc"), wineFunction(netapi,"NETAPI_IsLocalComputer"));
  const wksta = wineFunction(netapi, "NetWkstaGetInfo");
  const pack = wksta.slice(indexOf(wksta,"size = sizeof(WKSTA_INFO_102)"), indexOf(wksta,"LsaFreeMemory(DomainInfo)"));
  writeFileSync(join(work, "wine-netapi-wksta.inc"), pack.replace("DomainInfo->DomainName.Buffer", "computerName"));

  for (const [index, [dll, names, base]] of [
    ["dsound", { DirectSoundCreate: 3, DirectSoundCreate8: 3, DirectSoundEnumerateA: 2, DirectSoundEnumerateW: 2 }],
    ["winmm", winmm],
    ["shell32", {
      ...services.shfolder, ExtractIconW:3, ExtractAssociatedIconW:3, ExtractAssociatedIconA:3,
      ExtractIconExW:5, ExtractIconExA:5, SHFileOperationW:1, CommandLineToArgvW:2,
      DragAcceptFiles:2, DragFinish:1, DragQueryFileA:4, DragQueryFileW:4, DragQueryPoint:2,
      Shell_NotifyIconA:2, Shell_NotifyIconW:2, SHGetFileInfoW:5, SHGetIDListFromObject:2,
      SHGetMalloc:1, SHAlloc:1, SHFree:1, SHCoCreateInstance:5,
      ShellExecuteExW:1, ShellExecuteW:6,
      ILFindLastID:1, ILRemoveLastID:1, ILClone:1, ILCloneFirst:1, ILFree:1,
      ILGetSize:1, ILGetNext:1, ILCombine:2, ILIsEqual:2, ILIsParent:3, ILFindChild:2,
      SHGetPathFromIDListEx:4, SHGetPathFromIDListW:2, SHGetPathFromIDListA:2,
      SHSimpleIDListFromPath:1, SHParseDisplayName:5, SHILCreateFromPath:3,
      SHCreateItemFromIDList:3, SHCreateItemFromParsingName:4, SHCreateItemInKnownFolder:5,
      SHGetKnownFolderIDList:4, SHGetKnownFolderItem:5, SHCreateItemWithParent:5,
      SHBindToParent:4, SHBindToFolderIDListParentEx:6, SHBindToFolderIDListParent:5,
      SHGetDesktopFolder:1, SHBindToObject:5, SHGetFolderLocation:5,
      SHGetSpecialFolderLocation:3, SHCloneSpecialIDList:3,
    }],
    ["ws2_32", winsock],
    ["wininet", {
      InternetCheckConnectionA:3, InternetCheckConnectionW:3, InternetAttemptConnect:1, InternetGetConnectedState:2,
      InternetOpenA:5, InternetOpenW:5, InternetCloseHandle:1, InternetConnectA:8, InternetConnectW:8,
      InternetSetStatusCallback:2, InternetSetStatusCallbackA:2, InternetSetStatusCallbackW:2,
      InternetSetOptionA:4, InternetSetOptionW:4, InternetQueryOptionA:4, InternetQueryOptionW:4,
      HttpOpenRequestA:8, HttpOpenRequestW:8, HttpSendRequestA:5, HttpSendRequestW:5, InternetReadFile:4,
      HttpQueryInfoA:5, HttpQueryInfoW:5,
    }],
    ["iphlpapi", { GetAdaptersInfo:2, GetNetworkParams:2, GetAdaptersAddresses:5 }, 0x68100000],
    ["netutils", { ...netBuffers, NetapipBufferAllocate:2 }, 0x68200000],
    ["wkscli", { NetWkstaGetInfo:3 }, 0x68300000],
  ].entries()) {
    writeFileSync(join(work,"i386.def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+
      Object.entries(names).map(([name,n])=>name+"@"+(n*4)).join("\n")+"\n");
    runZig("dlltool","-m","i386","-k","-d","i386.def","-l","i386-"+dll+".lib");
    const exports = Object.entries(names)
      .map(([n,k])=>`${n}=_${n}@${4*k}`+(ordinals.get(dll)?.get(n) ?? ""));
    if (dll==="shell32") exports.push("SHGetPathFromIDListAlloc=_SHGetPathFromIDListAlloc@12 @853 NONAME");
    writeFileSync(
      join(work, "media.def"),
      `LIBRARY ${dll}.dll
EXPORTS
` + exports.join("\n"),
    );
    runZig("cc", "-target", "x86-windows-gnu", ...cc, "-c", join(dll === "shell32" || dll === "dsound" || dll === "ws2_32" ? gui : here, dll + ".c"), "-o", "media.obj");
    runZig(
      "lld-link",
      "/dll",
      "/noentry",
      "/machine:x86",
      "/nodefaultlib",
      "/safeseh:no",
      `/base:0x${(base ?? 0x67000000 + index * 0x100000).toString(16)}`,
      "/def:media.def",
      "/implib:unused.lib",
      "/out:" + String(join(out, "i386-" + dll + ".dll")),
      "media.obj",
      ...(dll==="shell32" ? ["i386-ntdll.lib","window.obj"] : []),
      ...(dll==="winmm" ? ["graphics-user32.lib"] : []),
      ...(dll==="ws2_32" || dll==="iphlpapi" || dll==="wkscli" ? ["i386-msvcrt.lib"] : []),
      ...(dll==="iphlpapi" ? ["i386-advapi32.lib","i386-ntdll.lib"] : []),
      ...(dll==="wkscli" ? ["i386-netutils.lib"] : []),
      "i386-kernel32.lib",
      "guest-gui-32.obj",
    );
  }
  // OpenAL uses cdecl exports and no Wine ordinal table. Link under its
  // guest filename so the import library can be used by PE32 fixtures.
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(here,"openal32.c"),"-o","openal32.obj");
  runZig("lld-link","/lldmingw","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x67600000",
    "/implib:i386-openal32.lib","/out:openal32.dll","openal32.obj","guest-gui-32.obj","i386-kernel32.lib");
  copyFileSync(join(work,"openal32.dll"),join(out,"i386-openal32.dll"));
  // Use the same generated Wine enumeration, A/W converters and COM
  // vtables as the native-width input library. Only the ABI changes.
  buildD3D9Fixture(zig,work,{runtime:true,i386:true});
  copyFileSync(join(work,"i386-d3d9.dll"),join(out,"i386-d3d9.dll"));
  runZig("cc","-target","x86-windows-gnu",...cc,"-c",join(gui,"dinput8.c"),"-o","i386-input.obj");
  runZig("lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/base:0x67800000",
    "/export:DirectInput8Create=_DirectInput8Create@20,@1","/implib:i386-dinput8.lib",
    "/out:"+join(out,"i386-dinput8.dll"),"i386-input.obj","guest-gui-32.obj","i386-kernel32.lib","graphics-user32.lib","i386-msvcrt.lib");
  writeFileSync(
    join(work, "user32-32.def"),
    readText(join(gui, "user32.def")).split("\n; AMD64 only\n", 1)[0] +
      "\n" +
      Object.keys(userExports).join("\n"),
  );
  runZig(
    "lld-link",
    "/dll",
    "/noentry",
    "/machine:x86",
    "/nodefaultlib",
    "/safeseh:no",
    "/base:0x66000000",
    "/def:user32-32.def",
    "/implib:unused.lib",
    "/out:" + String(join(out, "i386-user32.dll")),
    "user32-32.obj",
    "window.obj",
    "guest-gui-32.obj",
    ...Object.keys(services).map((n) => "i386-" + n + ".lib"),
  );
}
