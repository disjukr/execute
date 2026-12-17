#include <windows.h>
#include <stdio.h>
#include <share.h>
#include <stdarg.h>
#include <stddef.h>
#include <wchar.h>
#include <wctype.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#define CHECK(value,code) do { if (!(value)) ExitProcess(code); } while (0)
extern int __cdecl _get_stream_buffer_pointers(FILE *,char ***,char ***,int **);
__declspec(dllimport) int __cdecl _o__wrename(const WCHAR *,const WCHAR *);
__declspec(dllimport) int __cdecl _o__wrmdir(const WCHAR *);
__declspec(dllimport) int __cdecl _o__fileno(FILE *);
__declspec(dllimport) intptr_t __cdecl _o__get_osfhandle(int);
__declspec(dllimport) int __cdecl _o__setmode(int,int);
__declspec(dllimport) int __cdecl _o__isctype(int,int);
__declspec(dllimport) int __cdecl _o__resetstkoflw(void);
__declspec(dllimport) int __cdecl _o__wfopen_s(FILE **,const WCHAR *,const WCHAR *);
__declspec(dllimport) int __cdecl _o_iswupper(wint_t);
__declspec(dllimport) int __cdecl _o_wmemmove_s(wchar_t *,size_t,const wchar_t *,size_t);

static unsigned invalid_parameters;
static void __cdecl invalid_parameter(const WCHAR *expression,const WCHAR *function,
                                     const WCHAR *file,unsigned line,uintptr_t reserved)
{
    ++invalid_parameters;
}

static void check_spell_exports(void)
{
    CHECK(wctype("upper")==_UPPER && wctype("digit")==_DIGIT && !wctype("bogus") &&
          _o__isctype('F',_HEX)==_HEX && !_o__isctype('g',_HEX) &&
          _o_iswupper(L'A') && _o_iswupper(L'\x03a9') && !_o_iswupper(L'\x03c9') &&
          !_o_iswupper(WEOF),50);
    WCHAR text[]=L"abcd";
    CHECK(!_o_wmemmove_s(text+1,4,text,3) && text[1]==L'a' && text[2]==L'b' &&
          text[3]==L'c' && !text[4] && !_o_wmemmove_s(NULL,0,NULL,0),51);
    _invalid_parameter_handler previous=_set_invalid_parameter_handler(invalid_parameter);
    CHECK(_o_wmemmove_s(text,1,text+1,2)==ERANGE && *_errno()==ERANGE &&
          invalid_parameters==1 && text[0]==L'a' && text[3]==L'c',52);
    _set_invalid_parameter_handler(previous);
    SetLastError(0);
    /* The guest VM currently rejects guard page protection. */
    CHECK(!_o__resetstkoflw() && GetLastError()==ERROR_NOT_SUPPORTED,53);
    FILE *wide=NULL;
    CHECK(!_o__wfopen_s(&wide,L"C:\\Fixture\\data.bin",L"rb") &&
          wide && fgetc(wide)=='a' && !fclose(wide),54);
    wide=(FILE *)1;
    CHECK(_o__wfopen_s(&wide,L"C:\\Fixture\\missing.bin",L"rb")==ENOENT && !wide,55);
}
static int emit(FILE *file,const char *format,...)
{
    va_list args;
    va_start(args,format);
    int result=__stdio_common_vfprintf(0,file,format,NULL,args);
    va_end(args);
    return result;
}

static ULONGLONG file_ticks(FILETIME value)
{
    return ((ULONGLONG)value.dwHighDateTime << 32) | value.dwLowDateTime;
}

static void check_metadata(void)
{
    const WCHAR *source=L"C:\\Fixture\\occupied.bin",*copy=L"C:\\Fixture\\copy.bin";
    const FILETIME stamp={0x12345678,0x01da0042};
    FILETIME saved,coarse,precise;
    HANDLE file=CreateFileW(source,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    CHECK(file!=INVALID_HANDLE_VALUE && !SetFileTime(file,NULL,NULL,&stamp) &&
          GetLastError()==ERROR_ACCESS_DENIED && CloseHandle(file),29);
    file=CreateFileW(source,FILE_WRITE_ATTRIBUTES,0,NULL,OPEN_EXISTING,0,NULL);
    CHECK(file!=INVALID_HANDLE_VALUE && SetFileTime(file,NULL,NULL,&stamp) && CloseHandle(file),30);
    CHECK(SetFileAttributesW(source,FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_HIDDEN) &&
          GetFileAttributesW(source)==(FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_HIDDEN),31);
    CHECK(CreateFileW(source,GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE &&
          GetLastError()==ERROR_ACCESS_DENIED,32);
    CHECK(!CopyFile2(source,copy,NULL),33);
    CHECK(GetFileAttributesW(copy)==FILE_ATTRIBUTE_READONLY,34);
    file=CreateFileW(copy,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    CHECK(file!=INVALID_HANDLE_VALUE && GetFileTime(file,NULL,NULL,&saved) &&
          file_ticks(saved)==file_ticks(stamp) && CloseHandle(file),35);
    COPYFILE2_EXTENDED_PARAMETERS parameters={.dwSize=sizeof(parameters),.dwCopyFlags=COPY_FILE_FAIL_IF_EXISTS};
    CHECK(CopyFile2(source,copy,&parameters)==HRESULT_FROM_WIN32(ERROR_FILE_EXISTS),36);
    CHECK(SetFileAttributesW(source,FILE_ATTRIBUTE_NORMAL) &&
          GetFileAttributesW(source)==FILE_ATTRIBUTE_NORMAL,37);
    GetSystemTimeAsFileTime(&coarse);
    GetSystemTimePreciseAsFileTime(&precise);
    CHECK(file_ticks(precise)+10000000>=file_ticks(coarse) &&
          file_ticks(precise)<=file_ticks(coarse)+10000000,38);
    const WCHAR *alias=L"C:\\Fixture\\alias.bin";
    CHECK(CreateHardLinkW(alias,source,NULL),39);
    HANDLE first=CreateFileW(source,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    CHECK(first!=INVALID_HANDLE_VALUE &&
          CreateFileW(alias,GENERIC_WRITE,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE &&
          GetLastError()==ERROR_SHARING_VIOLATION,40);
    HANDLE second=CreateFileW(alias,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    BY_HANDLE_FILE_INFORMATION a,b;
    FILE_STANDARD_INFO standard;
    CHECK(second!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(first,&a) &&
          GetFileInformationByHandle(second,&b) && a.nNumberOfLinks==2 && b.nNumberOfLinks==2 &&
          a.dwVolumeSerialNumber==b.dwVolumeSerialNumber && a.nFileIndexHigh==b.nFileIndexHigh &&
          a.nFileIndexLow==b.nFileIndexLow && GetFileInformationByHandleEx(second,FileStandardInfo,&standard,sizeof(standard)) &&
          standard.NumberOfLinks==2 && CloseHandle(second) && CloseHandle(first),41);
    CHECK(DeleteFileW(alias) && GetFileAttributesW(source)==FILE_ATTRIBUTE_NORMAL &&
          GetFileAttributesW(alias)==INVALID_FILE_ATTRIBUTES,43);
}

static void check_legacy_stream_lock(void)
{
    /* MinGW's legacy stdio wrappers lock dynamically opened streams via
     * the critical section following the public MSVCRT FILE. */
    struct legacy_file {
        char *ptr;
        int count;
        char *base;
        int flags, descriptor, ch, size;
        char *name;
        CRITICAL_SECTION lock;
    };
    _Static_assert(offsetof(struct legacy_file,lock)==48,"AMD64 FILE layout");
    FILE *stream=fopen("C:\\Fixture\\legacy.log","w");
    struct legacy_file *view=(struct legacy_file *)stream;
    CHECK(stream && view->descriptor>=3 && view->descriptor==_o__fileno(stream),74);
    CHECK(view->lock.LockCount==-1 && TryEnterCriticalSection(&view->lock),75);
    _lock_file(stream);
    CHECK(view->lock.RecursionCount==2 && emit(stream,"log %d\n",12)==7,76);
    _unlock_file(stream);
    CHECK(view->lock.RecursionCount==1 && !fflush(stream),77);
    LeaveCriticalSection(&view->lock);
    CHECK(!fclose(stream),78);
    char bytes[8];
    stream=fopen("C:\\Fixture\\legacy.log","rb");
    CHECK(stream && fread(bytes,1,sizeof(bytes),stream)==8 && !fclose(stream) &&
          bytes[0]=='l' && bytes[4]=='1' && bytes[5]=='2' && bytes[6]=='\r' && bytes[7]=='\n',79);
}

static void check_text_files(void)
{
    static const WCHAR path[]=L"C:\\Fixture\\mixed.dat";
    FILE *stream=NULL;
    char buf[24]={0}, staging[3];
    fpos_t position;
    CHECK(!_o__wfopen_s(&stream,path,L"wb") && fwrite("\0\n",1,2,stream)==2 && !fclose(stream),60);
    CHECK(!_o__wfopen_s(&stream,path,L"a") && fputwc(L'A',stream)=='A' &&
          fputwc(L'\n',stream)=='\n' && fwrite("B\rC\nD",1,5,stream)==5 && !fclose(stream),61);
    CHECK(!_o__wfopen_s(&stream,path,L"r") && !setvbuf(stream,staging,_IOFBF,sizeof(staging)) &&
          !fseek(stream,2,SEEK_SET) && fgetwc(stream)=='A' && fgetc(stream)=='\n' &&
          !fgetpos(stream,&position) && position==5,62);
    CHECK(fgetc(stream)=='B' && fgetc(stream)=='\r' && !fgetpos(stream,&position) && position==7 &&
          !fseek(stream,0,SEEK_CUR) && fgetwc(stream)=='C' && ungetwc('X',stream)=='X' &&
          fgetwc(stream)=='X' && fgetwc(stream)=='\n' && fgetwc(stream)=='D' &&
          fgetwc(stream)==WEOF && !fclose(stream),63);
    CHECK(!_o__wfopen_s(&stream,path,L"at+") && !fseek(stream,0,SEEK_SET) &&
          fwrite("\x1a!",1,2,stream)==2 && !fseek(stream,2,SEEK_SET) && fread(buf,1,sizeof(buf),stream)==7 &&
          buf[0]=='A' && buf[1]=='\n' && buf[3]=='\r' && buf[6]=='D' &&
          fgetc(stream)==EOF && !fclose(stream),64);
    CHECK(!_o__wfopen_s(&stream,path,L"rb") && fread(buf,1,sizeof(buf),stream)==13 &&
          !buf[0] && buf[1]=='\n' && buf[2]=='A' && buf[3]=='\r' && buf[4]=='\n' &&
          buf[8]=='\r' && buf[9]=='\n' && buf[10]=='D' && buf[11]==26 && buf[12]=='!' && !fclose(stream),65);
    CHECK(!_o__wfopen_s(&stream,path,L"wt+") && stream,66);
    const int fd=_o__fileno(stream);
    CHECK(_write(fd,"One\nTwo\rX",9)==9 && !fseek(stream,0,SEEK_SET),67);
    CHECK(_read(fd,buf,4)==4 && buf[0]=='O' && buf[3]=='\n' &&
          _read(fd,buf,4)==4 && buf[0]=='T' && buf[3]=='\r',68);
    CHECK(_o__setmode(fd,_O_BINARY)==_O_TEXT && _read(fd,buf,1)==1 && buf[0]=='X',69);
    CHECK(!fseek(stream,0,SEEK_SET) && _read(fd,buf,sizeof(buf))==10 &&
          buf[3]=='\r' && buf[4]=='\n' && buf[9]=='X' && !fclose(stream),70);

    int pair[2];
    CHECK(!_pipe(pair,128,_O_TEXT),71);
    int duplicate=_dup(pair[1]);
    CHECK(duplicate>=0 && _write(duplicate,"x\ny",3)==3 && !_close(duplicate) && !_close(pair[1]),72);
    CHECK(_o__setmode(pair[0],_O_BINARY)==_O_TEXT && _read(pair[0],buf,4)==4 &&
          buf[1]=='\r' && buf[2]=='\n' && buf[3]=='y' && !_close(pair[0]),73);
}

void WINAPI start(void)
{
    FILE *stream=_wfsopen(L"C:\\Fixture\\data.bin",L"wb+",_SH_DENYNO);
    CHECK(stream,10);
    const int fd=_o__fileno(stream);
    FILE_STANDARD_INFO descriptor_info;
    CHECK(fd>=3 && GetFileInformationByHandleEx((HANDLE)_o__get_osfhandle(fd),
          FileStandardInfo,&descriptor_info,sizeof(descriptor_info)) && descriptor_info.EndOfFile.QuadPart==0,44);
    CHECK(_o__setmode(fd,_O_BINARY)==_O_BINARY && _o__setmode(fd,_O_TEXT)==_O_BINARY &&
          _o__setmode(fd,0)==-1 && *_errno()==EINVAL &&
          _o__setmode(fd,_O_BINARY)==_O_TEXT,48);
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
    CHECK(_o__get_osfhandle(fd)==-1 && *_errno()==EBADF,45);
    CHECK(_o__setmode(fd,_O_BINARY)==-1 && *_errno()==EBADF,49);

    stream=_fsopen("C:\\Fixture\\data.bin","rb",_SH_DENYNO);
    char copied[6]={0};
    CHECK(stream && fread(copied,1,5,stream)==5 && copied[4]=='2' && !fclose(stream),20);
    check_spell_exports();
    stream=_fsopen("C:\\Fixture\\data.bin","rt",_SH_DENYNO);
    CHECK(stream && fgetc(stream)=='a' && !fclose(stream),21);
    check_legacy_stream_lock();
    check_text_files();
    HANDLE raw=CreateFileW(L"C:\\Fixture\\data.bin",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    CHECK(raw!=INVALID_HANDLE_VALUE && SetStdHandle(STD_INPUT_HANDLE,raw),22);
    stream=__acrt_iob_func(0);
    CHECK(_o__fileno(stream)==0 && (HANDLE)_o__get_osfhandle(0)==raw,46);
    CHECK(stream && stream==__acrt_iob_func(0) && fgetc(stream)=='a' && !fclose(stream),23);
    CHECK(_o__fileno(stream)==-1 && _o__get_osfhandle(0)==-1 && *_errno()==EBADF,47);
    CHECK(_o__wrename(L"C:\\Fixture\\data.bin",L"C:\\Fixture\\occupied.bin")==-1 && *_errno()==EEXIST,24);
    CHECK(!_o__wrename(L"C:\\Fixture\\data.bin",L"C:\\Fixture\\renamed.bin"),25);
    CHECK(_o__wrename(L"C:\\Fixture\\data.bin",L"C:\\Fixture\\unused.bin")==-1 && *_errno()==ENOENT,26);
    CHECK(!_o__wrmdir(L"C:\\Fixture\\empty") && _o__wrmdir(L"C:\\Fixture\\empty")==-1 && *_errno()==ENOENT,27);
    CHECK(_o__wrmdir(L"C:\\Fixture")==-1,28);
    check_metadata();
    ExitProcess(42);
}
