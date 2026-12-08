import assert from 'node:assert/strict';
import {copyFileSync,mkdirSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {join,resolve} from 'node:path';
import {tmpdir} from 'node:os';
import {runCommand} from '../../build-tools.js';

const [arg,mode]=process.argv.slice(2);
const composedNotify=mode==='--composed-notify',composed=mode==='--composed' || composedNotify;
assert(arg && process.argv.length<=4 && (!mode || composed),'Usage: node build.mjs OUTPUT [--composed | --composed-notify]');
const output=resolve(arg),here=import.meta.dirname;
const work=mkdtempSync(join(tmpdir(),'execute-updown-pe-'));
const run=(...args)=>runCommand([process.env.ZIG ?? 'zig',...args],work);
const symbols={
  kernel32:['GetCurrentThreadId','GetProcessHeap','HeapAlloc','HeapFree','SetLastError','GetLastError',
    'EnterCriticalSection','LeaveCriticalSection','GetModuleHandleW','GetProcAddress','ExitProcess'],
  user32:['RegisterClassW','CreateWindowExW','DestroyWindow','DefWindowProcW','BeginPaint','EndPaint',
    'FillRect','GetClientRect','GetParent','GetWindowLongW','GetWindowLongPtrW','SendMessageW','IsWindow',
    'PostQuitMessage','InvalidateRect','GetMessageW','DispatchMessageW'],
  gdi32:['CreateSolidBrush','DeleteObject'],
  msvcrt:['_cputs'],
  comctl32:['execute_CreateUpDownControl @16 NONAME','InitCommonControlsEx',
    ...(composed?['ImageList_GetIconSize','ImageList_GetImageCount','ImageList_Destroy',
      'SetWindowSubclass @410 NONAME','RemoveWindowSubclass @412 NONAME','DefSubclassProc @413 NONAME']:[]),
    ...(composedNotify?['execute_SendNotify @341 NONAME']:[])],
  ...(composed?{shell32:['Shell_GetImageLists @71 NONAME','ExecuteTestRetireShellImageLists']}:{}),
};
try {
  for (const [dll,names] of Object.entries(symbols)) {
    writeFileSync(join(work,dll+'.def'),'LIBRARY '+dll+'.dll\nEXPORTS\n'+names.join('\n')+'\n');
    run('dlltool','-m','i386:x86-64','-d',dll+'.def','-l',dll+'.lib');
  }
  for(const name of ['updown','probe']) run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding',
    '-fno-builtin','-Werror',...(composed && name==='probe'?['-DCOMCTL_UPDOWN_COMPOSED']:[]),
    ...(composedNotify && name==='probe'?['-DCOMCTL_UPDOWN_NOTIFY']:[]),
    '-c',join(here,name+'.c'),'-o',name+'.obj');
  run('lld-link','/machine:x64','/dll','/noentry','/nodefaultlib','/dynamicbase','/timestamp:0',
    '/out:comctl32.dll','/implib:updown.lib','/def:'+join(here,'updown.def'),
    'updown.obj','kernel32.lib','user32.lib','gdi32.lib');
  run('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib','/timestamp:0',
    '/out:probe.exe','probe.obj',...Object.keys(symbols).map(dll=>dll+'.lib'));
  for (const name of ['comctl32.dll','probe.exe']) {
    const pe=readFileSync(join(work,name));
    assert.equal(pe.readUInt16LE(pe.readUInt32LE(0x3c)+4),0x8664);
  }
  mkdirSync(output,{recursive:true});
  for (const name of ['comctl32.dll','probe.exe','updown.obj'])
    copyFileSync(join(work,name),join(output,name));
} finally {
  rmSync(work,{recursive:true,force:true});
}
