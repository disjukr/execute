// Guest PE exports implemented in the corresponding port translation unit.
export const kernel = {
  GetCommandLineA: 0,
  GetModuleHandleA: 1,
  GetModuleFileNameA: 3,
  GetStartupInfoA: 1,
  GetStdHandle: 1,
  GetFileType: 1,
  SetHandleCount: 1,
  GetEnvironmentStringsW: 0,
  FreeEnvironmentStringsW: 1,
  SetUnhandledExceptionFilter: 1,
  GlobalHandle: 1,
  InitializeCriticalSection: 1,
  InitializeCriticalSectionAndSpinCount: 2,
  DeleteCriticalSection: 1,
  EnterCriticalSection: 1,
  LeaveCriticalSection: 1,
  TryEnterCriticalSection: 1,
  InterlockedExchange: 2,
  InterlockedIncrement: 1,
  InterlockedDecrement: 1,
  InterlockedCompareExchange: 3,
};
// Imported optional functions fail explicitly if the guest enters an unavailable path.
export const optional = {
  kernel32:
    "FlushFileBuffers FreeEnvironmentStringsA GetEnvironmentStrings GetProcAddress IsBadCodePtr IsBadReadPtr IsBadWritePtr LoadLibraryA RtlUnwind SetEndOfFile SetFilePointer SetStdHandle UnhandledExceptionFilter"
      .trim()
      .split(/\s+/),
  gdi32:
    "CreatePalette GetNearestPaletteIndex GetSystemPaletteEntries RealizePalette ResizePalette SelectPalette SetPaletteEntries SetSystemPaletteUse TextOutA"
      .trim()
      .split(/\s+/),
  user32: [],
};
export const gdi = {
  CreateCompatibleDC: 1,
  DeleteDC: 1,
  CreateDIBSection: 6,
  DeleteObject: 1,
  GetDIBColorTable: 4,
  SetDIBColorTable: 4,
  GetStockObject: 1,
  GetDeviceCaps: 2,
  StretchBlt: 11,
};
export const user = {
  CreateDialogParamA: 5,
  EndDialog: 2,
  IsZoomed: 1,
  MoveWindow: 6,
  SetCursor: 1,
  SetWindowPos: 7,
  PeekMessageA: 5,
  DispatchMessageA: 1,
  GetMessageA: 4,
  TranslateMessage: 1,
  GetKeyboardState: 1,
  GetClientRect: 2,
  GetWindowRect: 2,
  GetDC: 1,
  ReleaseDC: 2,
  GetMenu: 1,
  LoadCursorA: 2,

  SetRect: 5,
  SetTimer: 4,
  ShowWindow: 2,
  SetWindowTextA: 2,
  SendMessageA: 4,
};
export const winmm = {
  timeGetTime: 0,
  joyGetDevCapsA: 3,
  joyGetPosEx: 2,
  midiOutOpen: 5,
  midiStreamOpen: 6,
  midiOutReset: 1,
  mmioOpenA: 3,
  mmioRead: 3,
  mmioDescend: 4,
  mmioAscend: 3,
  midiOutClose: 1,
  midiOutGetVolume: 2,
  midiOutLongMsg: 3,
  midiOutPrepareHeader: 3,
  midiOutUnprepareHeader: 3,
  midiStreamClose: 1,
  midiStreamOut: 3,
  midiStreamProperty: 3,
  midiStreamRestart: 1,
  midiStreamStop: 1,
};
