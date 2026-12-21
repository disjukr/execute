import assert from 'node:assert/strict';
import {copyFileSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {dirname,join,resolve} from 'node:path';
import {tmpdir} from 'node:os';
import {runCommand} from '../../build-tools.js';
import {writeBars} from './bar-build.mjs';
import {trackbarSource} from './trackbar-build.mjs';

const [path,mode]=process.argv.slice(2);
assert(path && process.argv.length<=4 && (!mode || ['--alpha-draw','--notify','--notify-alpha','--updown','--updown-notify'].includes(mode)),
  'Usage: build.mjs OUTPUT [--alpha-draw | --notify | --notify-alpha | --updown | --updown-notify]');
const draw=mode==='--alpha-draw' || mode==='--notify-alpha', notify=mode==='--notify' || mode==='--notify-alpha' || mode==='--updown-notify';
const updown=mode==='--updown' || mode==='--updown-notify', output=resolve(path);
const replaceIcon=!mode;
const base=dirname(import.meta.dirname), work=mkdtempSync(join(tmpdir(),'execute-comctl-capsule-'));
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],work);
const write=(name,data)=>writeFileSync(join(work,name),data);
const definitions=[
  ['comctl32-image-list','imagelist',['-DCOMCTL_RASTER','-DCOMCTL_ALPHA_PAIR',...(draw?['-DCOMCTL_ALPHA_DRAW']:[]),
    ...(replaceIcon?['-DCOMCTL_ICON_REPLACE']:[])]],
  ['comctl32-arrays','arrays',[]],
  ['comctl32-string','str_set_ptr',[]],
  ['comctl32-subclass','subclass',[]],
  ['comctl32-page','page',[]],
  ...(notify?[['comctl32-notify','notify',[]]]:[]),
  ...(updown?[['comctl32-updown','updown',[]]]:[]),
];
  const imageExports=['ImageList_Add','ImageList_Draw','ImageList_Remove','ImageList_SetIconSize',
  'ExecuteBeginOwnedImageListPair','ExecuteAppendOwnedImageListPixels',
  'ExecuteCommitOwnedImageListPair','ExecuteBorrowOwnedImageListPair',
  'ExecuteRetireOwnedImageListPair','ExecuteTestReadOwnedImagePixel'];
function imports(name,symbols) {
  write(name+'.def','LIBRARY '+name+'.dll\nEXPORTS\n'+symbols.join('\n')+'\n');
  run('dlltool','-m','i386:x86-64','-d',name+'.def','-l',name+'.lib');
}
try {
  imports('kernel32',['MulDiv','GetLastError','GetProcessHeap','HeapAlloc','HeapFree','HeapReAlloc','HeapValidate',
    'MultiByteToWideChar','WideCharToMultiByte','lstrlenW','lstrcpynW',
    'GetModuleHandleW','CompareStringOrdinal','FindResourceW','LoadResource','LockResource','SizeofResource',
    'LocalAlloc','LocalFree','LocalReAlloc','lstrcmpW','GetCurrentThreadId','GetCurrentProcessId','EnterCriticalSection','LeaveCriticalSection',
    ...(updown?['SetLastError']:[])]);
  imports('ntdll',['RtlEnterCriticalSection','RtlLeaveCriticalSection']);
  imports('msvcrt',['memset','qsort']);
  imports('user32',['LoadImageW','GetWindowThreadProcessId','IsWindowUnicode','GetWindowLongPtrW','SetWindowLongPtrW',
    'GetPropW','SetPropW','RemovePropW','CallWindowProcW','SetWindowPos','GetSysColorBrush','InvalidateRect','DrawTextW',
    'GetDlgCtrlID','GetKeyState','GetSysColor','GetFocus',
    'CopyRect','DrawEdge','DrawFocusRect','GetDpiForWindow','wsprintfW',
    'SendMessageW','ExecuteTaskDialogPanel','LoadStringW',
    'BeginDeferWindowPos','ClientToScreen','DeferWindowPos','DestroyCursor','EndDeferWindowPos','EqualRect',
    'GetCapture','GetClassNameW','GetDCEx','GetWindow','GetWindowRect','IntersectRect','IsRectEmpty','IsWindow',
    'MapWindowPoints','PeekMessageW','ReleaseCapture','SetCapture','SetCursor','SetParent','SystemParametersInfoW','TrackMouseEvent',
    'RegisterClassW','CreateWindowExW','DefWindowProcW','BeginPaint','EndPaint','FillRect','GetClientRect','GetParent',
    'DestroyWindow','GetDC','ReleaseDC','GetWindowLongW','SetWindowLongW','GetSystemMetrics',
    'GetMessageTime','GetMessagePos','SetRect','SetRectEmpty','OffsetRect','InflateRect','PtInRect',
    'NotifyWinEvent','FrameRect','UpdateWindow','KillTimer','SetTimer','GetCursorPos','WindowFromPoint','ScreenToClient','SetFocus',
    'LoadCursorW','RedrawWindow','ShowWindow',...(replaceIcon?['ExecuteReadImageListIcon','CreateIconFromResourceEx']:[])]);
  imports('gdi32',['CreateCompatibleDC','DeleteDC','DeleteObject','CreateDIBSection','GetObjectW',
    'SelectObject','BitBlt','CreateSolidBrush','SetBkMode','CreateFontIndirectW','GetTextMetricsW',
    'CreatePen','CreateBitmap','CreatePatternBrush','ExtTextOutW','LineTo','MoveToEx','OffsetWindowOrgEx',
    'SetBkColor','SetWindowOrgEx','RectVisible','PatBlt','PolyPolyline',
    'CreateCompatibleBitmap','Polygon','SetPolyFillMode',
    'GetTextExtentPoint32W','GetStockObject','GetDeviceCaps','SetTextColor',
    'AddFontMemResourceEx','RemoveFontMemResourceEx',...(draw?['GdiAlphaBlend']:[]),
    ...(replaceIcon?['ExecuteBlendImageListIcon']:[])]);

  const lines=[],ordinals=new Set(),names=new Set();
  let nextNamed=1000;
  function add(line) {
    const match=/^(\w+(?:=(?:\w+\.)?\w+)?)(?:\s+@(\d+)(?:\s+(NONAME))?)?$/.exec(line);
    assert(match,'Unexpected export declaration '+line);
    const [,target,ordinal,noname]=match;
    const n=ordinal?Number(ordinal):nextNamed++;
    const name=target.split('=')[0];
    assert(!ordinals.has(n),'Conflicting ordinal '+n);
    // New diagnostic names must not accidentally occupy an eager native
    // ordinal: only inspected Win32 ABI entries go below the reserved band.
    assert(ordinal?n<1000:n>=1000,'Unexpected fixture ordinal '+n);
    if (!noname) {
      assert(!names.has(name),'Duplicate named export '+name);
      names.add(name);
    }
    ordinals.add(n);
    lines.push(target+' @'+n+(noname?' NONAME':''));
  }
  for (const [dir,stem,flags] of definitions) {
    const def=readFileSync(join(base,dir,stem+'.def'),'utf8').trim().split(/\r?\n/);
    assert.deepEqual(def.slice(0,2).map(l=>l.trim()),['LIBRARY comctl32.dll','EXPORTS']);
    for (const line of def.slice(2)) if (line.trim()) {
      const entry=line.trim();
      // Standalone UpDown reserves @1000 for its one named-only export.
      // In the combined PE, assign the next free fixture named ordinal.
      add(dir==='comctl32-updown' && entry==='InitCommonControlsEx=execute_InitCommonControlsEx @1000' ?
        'InitCommonControlsEx=execute_InitCommonControlsEx' : entry);
    }
    run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
      ...flags,'-c',join(base,dir,stem+'.c'),'-o',stem+'.obj');
  }
  for (const name of imageExports) add(name);
  const controls=readFileSync(resolve(base,'../../vendor/wine/dlls/comctl32/commctrl.c'),'utf8');
  const scaleIcon=controls.match(/^HRESULT WINAPI LoadIconWithScaleDown\([^]*?^\}/m);
  assert(scaleIcon,'Missing Wine LoadIconWithScaleDown implementation');
  // Wine validates the structure here. Each ported class is registered by
  // its own implementation, including the optional UpDown fixture.
  const init=controls.match(/^BOOL WINAPI\s+InitCommonControlsEx\s*\([^]*?^\}/m);
  const legacyInit=controls.match(/^VOID WINAPI\s+InitCommonControls\s*\([^]*?^\}/m);
  assert(legacyInit,'Missing Wine InitCommonControls implementation');
  assert(init,'Missing Wine InitCommonControlsEx implementation');
  write('scale-icon.c','#define _COMCTL32_\n#include <windows.h>\n#include <commctrl.h>\n#define TRACE(...) ((void)0)\n'+
    scaleIcon[0]+'\n'+legacyInit[0]+'\n'+(updown?'':init[0].replace('InitCommonControlsEx','execute_InitCommonControlsEx')));
  run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-Werror',
    '-c','scale-icon.c','-o','scale-icon.obj');
  add('LoadIconWithScaleDown @381');
  add('InitCommonControls @17');
  add('ImageList_SetBkColor');
  add('ImageList_GetBkColor');
  const statusWindow=controls.match(/^HWND WINAPI\s+CreateStatusWindowW\s*\([^]*?^\}/m);
  assert(statusWindow,'Missing Wine CreateStatusWindowW implementation');
  write('create-status-window.inc',statusWindow[0].replace('CreateStatusWindowW','execute_CreateStatusWindowW')
    .replace('{','{\n    RECT rect;\n    if (!GetClientRect(parent, &rect) || !register_status_class()) return NULL;')
    .replace('CW_USEDEFAULT, CW_USEDEFAULT','0, rect.bottom > STATUS_HEIGHT ? rect.bottom - STATUS_HEIGHT : 0')
    .replace('CW_USEDEFAULT, CW_USEDEFAULT','rect.right, STATUS_HEIGHT'));
  run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror','-I',work,
    '-c',join(base,'comctl32-capsule','status-window.c'),'-o','status-window.obj');
  add('CreateStatusWindowW=execute_CreateStatusWindowW');
  const progress=readFileSync(resolve(base,'../../vendor/wine/dlls/comctl32/progress.c'),'utf8').replaceAll('\r\n','\n');
  const first=progress.indexOf('typedef struct'), last=progress.indexOf('void PROGRESS_Register (void)');
  assert(first>=0 && last>first);
  write('wine-progress.inc',progress.slice(first,last)
    .replace('COMCTL32_OpenThemeForWindow (hwnd, L"Progress");','')
    .replace('COMCTL32_CloseThemeForWindow (hwnd);','')
    .replace('if (!COMCTL32_IsThemed (hwnd)) dwExStyle','dwExStyle'));
  writeBars(base,write);
  write('wine-trackbar.inc',trackbarSource(resolve(base,'../../vendor/wine')));
  const views=['list-window','tree-window','progress-window','bar-window','trackbar-window'];
  for (const stem of views)
    run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror','-I',work,
      '-c',join(base,'comctl32-capsule',stem+'.c'),'-o',stem+'.obj');
  // Keep Wine's layout, selection, notification and item storage together.
  // The compact GDI renderer supplies the classic (unthemed) paint path.
  const tab=readFileSync(resolve(base,'../../vendor/wine/dlls/comctl32/tab.c'),'utf8').replaceAll('\r\n','\n');
  function tabRange(start,end) {
    const a=tab.indexOf(start), b=tab.indexOf(end,a+1);
    assert(a>=0 && b>a,'Missing Wine tab source range '+start+' ... '+end);
    return tab.slice(a,b);
  }
  write('wine-tab.inc',(
    tabRange('typedef struct','static void\nTAB_DrawLoneItemInterior')+
    tabRange('static inline void hottrack_refresh','static void\nTAB_EraseTabInterior')+
    tabRange('static inline DWORD TAB_GetRowCount','void\nTAB_Register'))
    .replace('static void TAB_DrawItemInterior(const TAB_INFO *, HDC, INT, RECT*);',
      'static void TAB_Refresh(const TAB_INFO *, HDC);\nstatic void TAB_DrawLoneItemInterior(const TAB_INFO *, int);')
    .replace('infoPtr = Alloc (sizeof(TAB_INFO));','$&\n  if (!infoPtr) return -1;')
    .replace('infoPtr->items           = DPA_Create(8);',
      '$&\n  if (!infoPtr->items) { SetWindowLongPtrW(hwnd, 0, 0); Free(infoPtr); return -1; }')
    .replaceAll('TEXTMETRICW fontMetrics;', 'TEXTMETRICW fontMetrics = {0};')
    .replaceAll('TEXTMETRICW text_metrics;', 'TEXTMETRICW text_metrics = {0};')
    .replaceAll('COMCTL32_IsThemed(infoPtr->hwnd)','FALSE')
    .replace('COMCTL32_OpenThemeForWindow (infoPtr->hwnd, L"Tab");','')
    .replace('COMCTL32_CloseThemeForWindow (infoPtr->hwnd);','')
    .replace('COMCTL32_RefreshSysColors();','InvalidateRect(hwnd, NULL, TRUE);')
    .replace('return COMCTL32_ThemeChanged (infoPtr->hwnd, L"Tab", TRUE, TRUE);','InvalidateRect(hwnd, NULL, TRUE); return 0;'));
  run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror','-I',work,
    '-c',join(base,'comctl32-capsule','tab-window.c'),'-o','tab-window.obj');
  run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
    '-c',join(base,'comctl32-capsule','task-dialog.c'),'-o','task-dialog.obj');
  add('TaskDialogIndirect=execute_TaskDialogIndirect @345');
  if (replaceIcon) {
    run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
      '-c',join(base,'shell-image-lists','icon32.c'),'-o','icon32.obj');
    add('ImageList_ReplaceIcon');
    add('ImageList_GetIcon');
  }
  if (!updown) add('InitCommonControlsEx=execute_InitCommonControlsEx');
  add('RegisterClassNameW');
  for (const forward of [
    '_TrackMouseEvent=user32.TrackMouseEvent',
    'DrawTextExPrivWrap=user32.DrawTextExW @416 NONAME',
    'ExtTextOutWrap=gdi32.ExtTextOutW @417 NONAME',
    'GetTextExtentPoint32Wrap=gdi32.GetTextExtentPoint32W @420 NONAME',
    'TextOutWrap=gdi32.TextOutW @421 NONAME',
  ]) add(forward);
  write('capsule.def','LIBRARY comctl32.dll\nEXPORTS\n'+lines.join('\n')+'\n');
  run('lld-link','/machine:x64','/dll','/noentry','/nodefaultlib','/dynamicbase','/timestamp:0',
    '/out:comctl32.dll','/implib:comctl32.lib','/def:capsule.def',
    ...definitions.map(([,stem])=>stem+'.obj'),'scale-icon.obj','status-window.obj','tab-window.obj','task-dialog.obj',
    ...views.map(stem=>stem+'.obj'),
    ...(replaceIcon?['icon32.obj']:[]),
    'kernel32.lib','ntdll.lib','user32.lib','gdi32.lib','msvcrt.lib');
  copyFileSync(join(work,'comctl32.dll'),output);
} finally {
  rmSync(work,{recursive:true,force:true});
}
