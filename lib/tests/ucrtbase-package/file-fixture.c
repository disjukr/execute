#include <windows.h>
#include <stdio.h>
#include <share.h>
#include <stdarg.h>
#include <wchar.h>
#include <errno.h>
#define CHECK(value,code) do { if (!(value)) ExitProcess(code); } while (0)
extern int __cdecl _get_stream_buffer_pointers(FILE *,char ***,char ***,int **);
__declspec(dllimport) int __cdecl _o__wrename(const WCHAR *,const WCHAR *);
__declspec(dllimport) int __cdecl _o__wrmdir(const WCHAR *);
static int emit(FILE *file,const char *format,...)
{
    va_list args;
    va_start(args,format);
    int result=__stdio_common_vfprintf(0,file,format,NULL,args);
    va_end(args);
    return result;
}
void WINAPI start(void)
{
    FILE *stream=_wfsopen(L"C:\\Fixture\\data.bin",L"wb+",_SH_DENYNO);
    CHECK(stream,10);
    char staging[8]; char **base,**cursor; int *count;
    _lock_file(stream);
    CHECK(setvbuf(stream,staging,_IOFBF,sizeof(staging))==0 &&
          _get_stream_buffer_pointers(stream,&base,&cursor,&count)==0 && *base==staging,11);
    CHECK(fwrite("ab",1,2,stream)==2 && *cursor==staging+2 && *count==6,12);
    _unlock_file(stream);
    CHECK(fputc('c',stream)=='c' && emit(stream,"%d",42)==2 && !fflush(NULL),13);
    fpos_t position;
    CHECK(!fgetpos(stream,&position),14); if(position!=5) ExitProcess(100+(UINT)position);
    CHECK(!fseek(stream,0,SEEK_SET) && fgetc(stream)=='a' && ungetc('X',stream)=='X' &&
          fgetc(stream)=='X' && fgetc(stream)=='b',15);
    CHECK(!_fseeki64(stream,1,SEEK_CUR) && fgetc(stream)=='4',16);
    CHECK(!fsetpos(stream,&position) && fputwc(L'\x03b1',stream)==0x03b1 && fputwc(L'\x03b2',stream)==0x03b2,17);
    CHECK(!fsetpos(stream,&position) && fgetwc(stream)==0x03b1 && ungetwc(0x03b3,stream)==0x03b3 &&
          fgetwc(stream)==0x03b3 && fgetwc(stream)==0x03b2,18);
    CHECK(!fclose(stream),19);

    stream=_fsopen("C:\\Fixture\\data.bin","rb",_SH_DENYNO);
    char copied[6]={0};
    CHECK(stream && fread(copied,1,5,stream)==5 && copied[4]=='2' && !fclose(stream),20);
    CHECK(!_fsopen("C:\\Fixture\\data.bin","rt",_SH_DENYNO),21);
    HANDLE raw=CreateFileW(L"C:\\Fixture\\data.bin",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    CHECK(raw!=INVALID_HANDLE_VALUE && SetStdHandle(STD_INPUT_HANDLE,raw),22);
    stream=__acrt_iob_func(0);
    CHECK(stream && stream==__acrt_iob_func(0) && fgetc(stream)=='a' && !fclose(stream),23);
    CHECK(_o__wrename(L"C:\\Fixture\\data.bin",L"C:\\Fixture\\occupied.bin")==-1 && *_errno()==EEXIST,24);
    CHECK(!_o__wrename(L"C:\\Fixture\\data.bin",L"C:\\Fixture\\renamed.bin"),25);
    CHECK(_o__wrename(L"C:\\Fixture\\data.bin",L"C:\\Fixture\\unused.bin")==-1 && *_errno()==ENOENT,26);
    CHECK(!_o__wrmdir(L"C:\\Fixture\\empty") && _o__wrmdir(L"C:\\Fixture\\empty")==-1 && *_errno()==ENOENT,27);
    CHECK(_o__wrmdir(L"C:\\Fixture")==-1,28);
    ExitProcess(42);
}
