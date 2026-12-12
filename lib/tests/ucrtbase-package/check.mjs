import assert from 'node:assert/strict';
import {readFileSync as read, writeFileSync as write, mkdtempSync, rmSync} from 'node:fs';
import {join,resolve} from 'node:path';
import {execFileSync} from 'node:child_process';
import {tmpdir} from 'node:os';
import {runInThisContext} from 'node:vm';
assert(process.argv[2], 'Usage: node lib/tests/ucrtbase-package/check.mjs RUNTIME_BUILD [UCRT_DLL]');
const runtime=resolve(process.argv[2]);
const ucrt=resolve(process.argv[3] ?? join(runtime,'assets','ucrtbase.dll'));
const work=mkdtempSync(join(tmpdir(),'execute-package-ucrt-'));
try {
const call=(...args)=>execFileSync(process.env.ZIG ?? 'zig',args,{cwd:work,stdio:'inherit'});
const def=(lib,names)=>{
  write(join(work,lib+'.def'),'LIBRARY '+lib+'.dll\nEXPORTS\n'+names.join('\n')+'\n');
  call('dlltool','-m','i386:x86-64','-d',lib+'.def','-l',lib+'.lib');
};
def('ucrtbase',['isalnum','isupper','islower','iswalnum','iswxdigit','_wcslwr_s','iswascii','iswcntrl','iswpunct','setlocale',
  '___mb_cur_max_func','___lc_collate_cp_func','__pctype_func','___lc_locale_name_func',
  '_lock_locales','_unlock_locales','btowc','strtof','atol','_errno','__stdio_common_vsprintf_s',
  'rand_s','_wgetcwd','_invoke_watson','_W_Getdays','_Getmonths','_Gettnames','_Strftime','_Wcsftime','log','logf',
  'strncpy','strrchr','strcat','strtol','strtoul','wcstod','wcstof','wcstoul','wcstoull',
  'acos','asin','atan','atan2','modf','pow','tanhf','sqrt','round',
  'getenv','__sys_nerr','strerror','strerror_s','mbrtowc','wcrtomb','div','__stdio_common_vswscanf',
  '_set_thread_local_invalid_parameter_handler','_set_errno','__stdio_common_vswprintf_s','toupper','wcsncpy',
  'towlower','_wcsnicmp','_wsplitpath_s','_itow_s','_ultow_s','_wtoi','_wcstoi64','_recalloc',
  'lroundf','roundf','_finite','_isnan','cosf','floor','sin','sinf','cos','ceil','tanf','atan2f','powf','sqrtf','exp','longjmp',
  '_localtime64_s','_tzset','cosh','_copysign','tanh','qsort_s']);
def('kernel32',['ExitProcess','GetCommandLineW','SetEnvironmentVariableW']);
def('api-ms-win-crt-private-l1-1-0',['_o_calloc','_o__calloc_base','_o__realloc_base','_o__free_base',
  '__uncaught_exceptions','__AdjustPointer','_o_atoi','_o_strtol','_o_qsort','_o__dsign','_o_realloc','_o_pow',
  '_o_acos','_o_ceil','_o_cos','_o_exp','_o_floor','_o_floorf','_o_fmod','_o_modf','_o_powf','_o_roundf',
  '_o_sin','_o_sqrtf','_o_strcpy_s','_o_tan',
  '_o_cosh','_o_exp2','_o_fabs','_o_isprint','log10','log2','_o_log10','_o_log2','_o_sinh','_o_tanh','_o__fpclass',
  '_o__splitpath_s','_o_mbstowcs_s',
  '__intrinsic_setjmp',
  '_o__localtime64',
  '_o__strtoui64','_o_wcsftime','_o_wcstombs_s',
  '_o___stdio_common_vsscanf','_o___stdio_common_vswscanf','_o_log10f']);
call('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-c',join(import.meta.dirname,'fixture.c'),'-o','probe.obj');
call('lld-link','/machine:x64','/entry:start','/subsystem:console','/nodefaultlib','/out:probe.exe',
  'probe.obj','ucrtbase.lib','kernel32.lib','api-ms-win-crt-private-l1-1-0.lib');
const asset=name=>read(join(runtime,'assets',name)), exe=read(join(work,'probe.exe'));
const run=runInThisContext(['process-services.js','pe.js','api-set-schema.js','run.js'].map(asset).join('\n')+'\nrunExecutable');
const mod=new WebAssembly.Module(asset('process.wasm'));
function execute(commandLine){
  return run(mod,exe,()=>{},{cwd:'C:\\Fixture\\',commandLine,imagePath:'C:\\Fixture\\probe.exe',
    libraries:{'kernelbase.dll':asset('kernelbase.dll'),'ucrtbase.dll':read(ucrt)}, request(q){
      if(q.op==='libraryOpen')return {status:2};
      if(q.op===7)return {status:0,values:[q.timeout]};
      throw Error(JSON.stringify(q));
    }});
}
assert.equal(execute('probe'),42);
assert.equal(execute('Timezone'),42);
assert.equal(execute('Watson')>>>0,0xc0000409);
console.log('PASS Wine CRT path, Unicode, buffer formatting/scanning, numerical and allocation routines, and private aliases');
} finally { rmSync(work,{recursive:true,force:true}); }
