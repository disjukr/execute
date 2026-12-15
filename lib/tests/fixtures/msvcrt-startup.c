/* No CRT startup library. Exercise the Windows DLL's own ANSI globals. */
#include <stddef.h>
#define IMPORT __declspec(dllimport)
IMPORT void __stdcall ExitProcess(unsigned long);
IMPORT char *__stdcall GetCommandLineA(void);
IMPORT char *_acmdln;
IMPORT char **__initenv;
IMPORT int __getmainargs(int *,char ***,char ***,int,int *);
IMPORT int strcmp(const char *,const char *);
IMPORT unsigned long long strlen(const char *);
IMPORT int atoi(const char *);
IMPORT int toupper(int);
IMPORT char *_strdup(const char *);
IMPORT void free(void *);
IMPORT double pow(double,double);

void start(void)
{
    int argc=0, new_mode=0;
    char **argv=NULL,**env=NULL;
    if (!_acmdln || strcmp(_acmdln,GetCommandLineA()) || _acmdln[0]!='"') ExitProcess(1);
    if (__getmainargs(&argc,&argv,&env,0,&new_mode) || !argv || !env || env!=__initenv)
        ExitProcess(2);
    if (argc!=6 || strcmp(argv[0],"C:\\Program Files\\Graphics Test.exe") ||
        strcmp(argv[1],"--cube") || strcmp(argv[2],"dx11") || strcmp(argv[3],"--bench") ||
        atoi(argv[4])!=3 || !argv[5] || *argv[5] || argv[6]) ExitProcess(3);
    char *copy=_strdup(argv[2]);
    if (!copy || copy==argv[2] || strlen(copy)!=4 || toupper(copy[0])!='D') ExitProcess(4);
    free(copy);
    if (pow(2,3)!=8) ExitProcess(5);
    ExitProcess(42);
}
