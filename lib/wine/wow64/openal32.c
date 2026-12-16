/* SPDX-License-Identifier: LGPL-2.1-or-later
 * OpenAL 1.1 PE32 entry points. Device/context handles and caller-owned
 * pointers stay in the guest. The browser owns the sample store, playback
 * queues and the audio clock shared by all threads in the process.
 * https://www.openal.org/documentation/openal-1.1-specification.pdf */
#include <windows.h>

#define API __declspec(dllexport)
typedef unsigned char boolean;
typedef struct device {
    struct device *next;
    unsigned error;
} Device;
enum { AL_PITCH=0x1003, AL_GAIN=0x100a, SCALAR_SLOTS=64 };
typedef struct {
    unsigned source,bits;
} Scalar;
typedef struct context {
    struct context *next;
    Device *device;
    unsigned error;
    Scalar scalars[2][SCALAR_SLOTS];
} Context;

static CRITICAL_SECTION lock={.LockCount=-1};
static Device *devices;
static Context *contexts,*current;
static unsigned device_error,no_context_error;
enum { BAD_DEVICE=0xa001, BAD_CONTEXT, BAD_ENUM, BAD_VALUE, NO_MEMORY };
enum { INVALID_NAME=0xa001, INVALID_ENUM, INVALID_VALUE, INVALID_OPERATION, OUT_OF_MEMORY };
static const char output[]="Execute Web Audio\0";
static const char extensions[]="ALC_ENUMERATION_EXT ALC_ENUMERATE_ALL_EXT";

static BOOL equal(const char *a,const char *b)
{
    if (!a || !b) return FALSE;
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static Device *find_device(Device *dev)
{
    for (Device *d=devices;d;d=d->next) if (d==dev) return d;
    return NULL;
}
static Context *find_context(Context *ctx)
{
    for (Context *c=contexts;c;c=c->next) if (c==ctx) return c;
    return NULL;
}
static void alc_error(Device *dev,unsigned error)
{
    Device *d=find_device(dev);
    unsigned *p=d ? &d->error : &device_error;
    if (!*p) *p=error;
}
static void al_error(unsigned error)
{
    unsigned *p=current ? &current->error : &no_context_error;
    if (!*p) *p=error;
}

/* Keep commands in sync with browser/openal.js. Scalars and vectors use
 * 32-bit words. PCM is the sole byte-sized payload. */
enum command {
    CREATE=1, DESTROY, SUSPEND, PROCESS, GEN_SOURCES, GEN_BUFFERS, DELETE_SOURCES, DELETE_BUFFERS,
    IS_SOURCE, IS_BUFFER, BUFFER_DATA, GET_BUFFER, SET_SOURCE, GET_SOURCE,
    SET_LISTENER, GET_LISTENER, SET_GLOBAL, GET_GLOBAL, PLAY, PAUSE, STOP, REWIND, QUEUE, UNQUEUE
};
unsigned DisplayAudio(unsigned,void *);
static unsigned submit(Context *ctx,enum command cmd,unsigned id,unsigned param,unsigned option,
                       const void *in,unsigned bytes,void *out,unsigned count)
{
    DWORD words[]={cmd,(DWORD)ctx,id,param,option,(DWORD)in,bytes,(DWORD)out,count};
    return DisplayAudio(9,words);
}
static void call(enum command cmd,unsigned id,unsigned param,unsigned option,
                 const void *in,unsigned bytes,void *out,unsigned count)
{
    EnterCriticalSection(&lock);
    if (!current) al_error(INVALID_OPERATION);
    else if ((bytes && !in) || (count && !out)) al_error(INVALID_VALUE);
    else {
        /* Integer and vector setters can also change a cached property.
         * Invalidate without reading a pointer supplied by the caller. */
        if (cmd==SET_SOURCE && (param==AL_PITCH || param==AL_GAIN))
            current->scalars[param==AL_GAIN][id%SCALAR_SLOTS].source=0;
        if (cmd==DELETE_SOURCES)
            for (unsigned i=0;i<SCALAR_SLOTS;i++)
                current->scalars[0][i].source=current->scalars[1][i].source=0;
        al_error(submit(current,cmd,id,param,option,in,bytes,out,count));
    }
    LeaveCriticalSection(&lock);
}
static void fail(unsigned error)
{
    EnterCriticalSection(&lock);
    al_error(error);
    LeaveCriticalSection(&lock);
}
API int alGetError(void)
{
    EnterCriticalSection(&lock);
    unsigned *p=current ? &current->error : &no_context_error;
    int error=*p;
    *p=0;
    LeaveCriticalSection(&lock);
    return error;
}

API Device *alcOpenDevice(const char *name)
{
    Device *dev=NULL;
    EnterCriticalSection(&lock);
    if (name && *name && !equal(name,output)) alc_error(NULL,BAD_DEVICE);
    else if ((dev=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*dev)))) {
        dev->next=devices;
        devices=dev;
    } else alc_error(NULL,NO_MEMORY);
    LeaveCriticalSection(&lock);
    return dev;
}
API boolean alcCloseDevice(Device *dev)
{
    boolean ok=0;
    EnterCriticalSection(&lock);
    Device **link=&devices;
    while (*link && *link!=dev) link=&(*link)->next;
    if (!*link) alc_error(NULL,BAD_DEVICE);
    else {
        Context *c=contexts;
        while (c && c->device!=dev) c=c->next;
        if (c) alc_error(dev,BAD_DEVICE);
        else {
            *link=dev->next;
            ok=HeapFree(GetProcessHeap(),0,dev);
        }
    }
    LeaveCriticalSection(&lock);
    return ok;
}
API Context *alcCreateContext(Device *dev,const int *attrs)
{
    Context *ctx=NULL;
    EnterCriticalSection(&lock);
    if (!find_device(dev)) { alc_error(NULL,BAD_DEVICE); goto done; }
    for (const int *p=attrs;p && *p;p+=2) {
        if (*p<0x1007 || *p>0x100b) { alc_error(dev,BAD_ENUM); goto done; }
        if (p[1]<0 || (*p==0x1009 && p[1]>1)) { alc_error(dev,BAD_VALUE); goto done; }
    }
    ctx=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*ctx));
    if (!ctx || submit(ctx,CREATE,0,0,0,NULL,0,NULL,0)) {
        if (ctx) HeapFree(GetProcessHeap(),0,ctx);
        alc_error(dev,NO_MEMORY);
        ctx=NULL;
    } else {
        ctx->device=dev;
        ctx->next=contexts;
        contexts=ctx;
    }
done:
    LeaveCriticalSection(&lock);
    return ctx;
}
API void alcDestroyContext(Context *ctx)
{
    EnterCriticalSection(&lock);
    Context **link=&contexts;
    while (*link && *link!=ctx) link=&(*link)->next;
    if (!*link) alc_error(NULL,BAD_CONTEXT);
    else {
        if (ctx==current) current=NULL;
        *link=ctx->next;
        submit(ctx,DESTROY,0,0,0,NULL,0,NULL,0);
        HeapFree(GetProcessHeap(),0,ctx);
    }
    LeaveCriticalSection(&lock);
}
API boolean alcMakeContextCurrent(Context *ctx)
{
    EnterCriticalSection(&lock);
    boolean valid=!ctx || !!find_context(ctx);
    if (valid) current=ctx;
    else alc_error(NULL,BAD_CONTEXT);
    LeaveCriticalSection(&lock);
    return valid;
}
API Context *alcGetCurrentContext(void) { return current; }
API Device *alcGetContextsDevice(Context *ctx)
{
    EnterCriticalSection(&lock);
    Device *d=find_context(ctx) ? ctx->device : NULL;
    if (!d) alc_error(NULL,BAD_CONTEXT);
    LeaveCriticalSection(&lock);
    return d;
}
static void process_context(Context *ctx,enum command cmd)
{
    EnterCriticalSection(&lock);
    if (!find_context(ctx)) alc_error(NULL,BAD_CONTEXT);
    else if (submit(ctx,cmd,0,0,0,NULL,0,NULL,0)) alc_error(ctx->device,BAD_VALUE);
    LeaveCriticalSection(&lock);
}
API void alcProcessContext(Context *ctx) { process_context(ctx,PROCESS); }
API void alcSuspendContext(Context *ctx) { process_context(ctx,SUSPEND); }
API int alcGetError(Device *dev)
{
    EnterCriticalSection(&lock);
    Device *d=find_device(dev);
    unsigned *p=d ? &d->error : &device_error;
    int error=dev && !d ? BAD_DEVICE : *p;
    *p=0;
    LeaveCriticalSection(&lock);
    return error;
}
API const char *alcGetString(Device *dev,int name)
{
    const char *s=NULL;
    EnterCriticalSection(&lock);
    if (dev && !find_device(dev)) alc_error(NULL,BAD_DEVICE);
    else switch (name) {
    case 0: s="No error"; break;
    case BAD_DEVICE: s="Invalid device"; break;
    case BAD_CONTEXT: s="Invalid context"; break;
    case BAD_ENUM: s="Invalid enum"; break;
    case BAD_VALUE: s="Invalid value"; break;
    case NO_MEMORY: s="Out of memory"; break;
    case 0x1004: case 0x1005: case 0x1012: case 0x1013: s=output; break;
    case 0x1006: s=extensions; break;
    case 0x310: case 0x311: s="\0"; break;
    default: alc_error(dev,BAD_ENUM);
    }
    LeaveCriticalSection(&lock);
    return s;
}
API void alcGetIntegerv(Device *dev,int name,int count,int *dst)
{
    /* The logical device accepts mono and stereo voices. The Web Audio
     * backend resamples each buffer to the physical endpoint as needed. */
    static const int attrs[]={0x1007,44100,0x1008,60,0x1009,0,0x100a,224,0x100b,32,0};
    EnterCriticalSection(&lock);
    if (!dst || count<=0) alc_error(dev,BAD_VALUE);
    else if ((dev || (name!=0x1000 && name!=0x1001)) && !find_device(dev)) alc_error(NULL,BAD_DEVICE);
    else if (name==0x1000 || name==0x1001) *dst=1;
    else if (name==0x1002) *dst=ARRAYSIZE(attrs);
    else if (name==0x1003) {
        if (count<ARRAYSIZE(attrs)) alc_error(dev,BAD_VALUE);
        else for (unsigned i=0;i<ARRAYSIZE(attrs);++i) dst[i]=attrs[i];
    }
    else if (name>=0x1007 && name<=0x100b) *dst=attrs[2*(name-0x1007)+1];
    else alc_error(dev,BAD_ENUM);
    LeaveCriticalSection(&lock);
}
API boolean alcIsExtensionPresent(Device *dev,const char *name)
{
    return equal(name,"ALC_ENUMERATION_EXT") || equal(name,"ALC_ENUMERATE_ALL_EXT");
}
API boolean alIsExtensionPresent(const char *name) { return 0; }
API const char *alGetString(int name)
{
    switch (name) {
    case 0: return "No error";
    case INVALID_NAME: return "Invalid name";
    case INVALID_ENUM: return "Invalid enum";
    case INVALID_VALUE: return "Invalid value";
    case INVALID_OPERATION: return "Invalid operation";
    case OUT_OF_MEMORY: return "Out of memory";
    case 0xb001: return "Execute";
    case 0xb002: return "1.1";
    case 0xb003: return output;
    case 0xb004: return "";
    default: fail(INVALID_ENUM); return NULL;
    }
}
static FARPROC lookup(const char *name,BOOL alc)
{
    if (!name || name[0]!='a' || name[1]!='l' || (name[2]=='c')!=alc) return NULL;
    return GetProcAddress(GetModuleHandleA("openal32.dll"),name);
}
API FARPROC alGetProcAddress(const char *name) { return lookup(name,FALSE); }
API FARPROC alcGetProcAddress(Device *dev,const char *name) { return lookup(name,TRUE); }

/* There is no guest capture device. Do not request a microphone. */
static void no_capture(void)
{
    EnterCriticalSection(&lock);
    alc_error(NULL,BAD_DEVICE);
    LeaveCriticalSection(&lock);
}
API Device *alcCaptureOpenDevice(const char *name,unsigned rate,int format,int samples)
{
    no_capture();
    return NULL;
}
API boolean alcCaptureCloseDevice(Device *dev) { no_capture(); return 0; }
API void alcCaptureStart(Device *dev) { no_capture(); }
API void alcCaptureStop(Device *dev) { no_capture(); }
API void alcCaptureSamples(Device *dev,void *data,int samples) { no_capture(); }

static void objects(enum command cmd,unsigned id,int count,const unsigned *in,unsigned *out)
{
    if (count<0) { fail(INVALID_VALUE); return; }
    if (count>65536) { fail(cmd==GEN_BUFFERS ? OUT_OF_MEMORY : INVALID_VALUE); return; }
    if (!count) return;
    BOOL read=cmd==GEN_SOURCES || cmd==GEN_BUFFERS || cmd==UNQUEUE;
    call(cmd,id,0,0,in,read ? 0 : 4*count,out,read ? count : 0);
}
API void alGenSources(int n,unsigned *ids) { objects(GEN_SOURCES,0,n,NULL,ids); }
API void alGenBuffers(int n,unsigned *ids) { objects(GEN_BUFFERS,0,n,NULL,ids); }
API void alDeleteSources(int n,const unsigned *ids) { objects(DELETE_SOURCES,0,n,ids,NULL); }
API void alDeleteBuffers(int n,const unsigned *ids) { objects(DELETE_BUFFERS,0,n,ids,NULL); }
API boolean alIsSource(unsigned id)
{
    int result=0;
    call(IS_SOURCE,id,0,0,NULL,0,&result,1);
    return result;
}
API boolean alIsBuffer(unsigned id)
{
    int result=0;
    call(IS_BUFFER,id,0,0,NULL,0,&result,1);
    return result;
}
API void alBufferData(unsigned id,int format,const void *data,int size,int frequency)
{
    if (size<0 || frequency<=0) { fail(INVALID_VALUE); return; }
    call(BUFFER_DATA,id,format,frequency,data,size,NULL,0);
}
API void alSourceQueueBuffers(unsigned id,int n,const unsigned *ids) { objects(QUEUE,id,n,ids,NULL); }
API void alSourceUnqueueBuffers(unsigned id,int n,unsigned *ids) { objects(UNQUEUE,id,n,NULL,ids); }
#define CONTROL(name,cmd) \
    API void alSource##name(unsigned id) { objects(cmd,0,1,&id,NULL); } \
    API void alSource##name##v(int n,const unsigned *ids) { objects(cmd,0,n,ids,NULL); }
CONTROL(Play,PLAY)
CONTROL(Pause,PAUSE)
CONTROL(Stop,STOP)
CONTROL(Rewind,REWIND)
#undef CONTROL

static unsigned width(int param)
{
    switch (param) {
    case 0x1004: case 0x1005: case 0x1006: return 3;
    case 0x100f: return 6;
    default: return 1;
    }
}
static void set_vector(enum command cmd,unsigned id,int param,int floating,const void *values,unsigned n)
{
    if (n!=width(param)) { fail(INVALID_ENUM); return; }
    call(cmd,id,param,floating,values,n*4,NULL,0);
}
/* Pitch and gain persist through playback, seek, queue and buffer changes.
 * Skip only bit-identical successful scalar writes in this context. Getters,
 * offsets and buffer bindings still reach the live audio endpoint. */
static void source_scalar(unsigned id,int param,int floating,const void *value)
{
    if (!floating || (param!=AL_PITCH && param!=AL_GAIN)) {
        set_vector(SET_SOURCE,id,param,floating,value,1);
        return;
    }
    unsigned bits;
    __builtin_memcpy(&bits,value,sizeof(bits));
    EnterCriticalSection(&lock);
    if (!current) al_error(INVALID_OPERATION);
    else {
        Scalar *slot=&current->scalars[param==AL_GAIN][id%SCALAR_SLOTS];
        if (!id || slot->source!=id || slot->bits!=bits) {
            unsigned error=submit(current,SET_SOURCE,id,param,1,&bits,4,NULL,0);
            if (error) { slot->source=0; al_error(error); }
            else *slot=(Scalar){id,bits};
        }
    }
    LeaveCriticalSection(&lock);
}
static void get_vector(enum command cmd,unsigned id,int param,int floating,void *values,unsigned n)
{
    if (n!=width(param)) { fail(INVALID_ENUM); return; }
    call(cmd,id,param,floating,NULL,0,values,n);
}

/* Scalar and vector forms share the same validation and representation.
 * Do not read a float[3] from a one-argument call with a mismatched enum. */
#define OBJECT(T,s,f) \
    API void alSource##s(unsigned id,int p,T v) { source_scalar(id,p,f,&v); } \
    API void alSource3##s(unsigned id,int p,T x,T y,T z) { set_vector(SET_SOURCE,id,p,f,(T[]){x,y,z},3); } \
    API void alSource##s##v(unsigned id,int p,const T *v) { set_vector(SET_SOURCE,id,p,f,v,width(p)); } \
    API void alGetSource##s(unsigned id,int p,T *v) { get_vector(GET_SOURCE,id,p,f,v,1); } \
    API void alGetSource##s##v(unsigned id,int p,T *v) { get_vector(GET_SOURCE,id,p,f,v,width(p)); } \
    API void alGetSource3##s(unsigned id,int p,T *x,T *y,T *z) { \
        T v[3]={0}; \
        if (!x || !y || !z) { fail(INVALID_VALUE); return; } \
        get_vector(GET_SOURCE,id,p,f,v,3); *x=v[0]; *y=v[1]; *z=v[2]; \
    } \
    API void alListener##s(int p,T v) { set_vector(SET_LISTENER,0,p,f,&v,1); } \
    API void alListener3##s(int p,T x,T y,T z) { set_vector(SET_LISTENER,0,p,f,(T[]){x,y,z},3); } \
    API void alListener##s##v(int p,const T *v) { set_vector(SET_LISTENER,0,p,f,v,width(p)); } \
    API void alGetListener##s(int p,T *v) { get_vector(GET_LISTENER,0,p,f,v,1); } \
    API void alGetListener##s##v(int p,T *v) { get_vector(GET_LISTENER,0,p,f,v,width(p)); } \
    API void alGetListener3##s(int p,T *x,T *y,T *z) { \
        T v[3]={0}; \
        if (!x || !y || !z) { fail(INVALID_VALUE); return; } \
        get_vector(GET_LISTENER,0,p,f,v,3); *x=v[0]; *y=v[1]; *z=v[2]; \
    } \
    API void alGetBuffer##s(unsigned id,int p,T *v) { get_vector(GET_BUFFER,id,p,f,v,1); } \
    API void alGetBuffer##s##v(unsigned id,int p,T *v) { get_vector(GET_BUFFER,id,p,f,v,1); } \
    API void alGetBuffer3##s(unsigned id,int p,T *x,T *y,T *z) { fail(INVALID_ENUM); } \
    API void alBuffer##s(unsigned id,int p,T v) { fail(INVALID_ENUM); } \
    API void alBuffer3##s(unsigned id,int p,T x,T y,T z) { fail(INVALID_ENUM); } \
    API void alBuffer##s##v(unsigned id,int p,const T *v) { fail(INVALID_ENUM); }
OBJECT(float,f,1)
OBJECT(int,i,0)
#undef OBJECT
API void alDopplerFactor(float value) { set_vector(SET_GLOBAL,0,0xc000,1,&value,1); }
API void alDopplerVelocity(float value) { set_vector(SET_GLOBAL,0,0xc001,1,&value,1); }
API void alSpeedOfSound(float value) { set_vector(SET_GLOBAL,0,0xc003,1,&value,1); }
API void alDistanceModel(int value) { set_vector(SET_GLOBAL,0,0xd000,0,&value,1); }
API void alEnable(int feature) { fail(INVALID_ENUM); }
API void alDisable(int feature) { fail(INVALID_ENUM); }
API boolean alIsEnabled(int feature) { fail(INVALID_ENUM); return 0; }
API float alGetFloat(int p) { float f=0; get_vector(GET_GLOBAL,0,p,1,&f,1); return f; }
API int alGetInteger(int p) { int n=0; get_vector(GET_GLOBAL,0,p,0,&n,1); return n; }
API boolean alGetBoolean(int p) { return alGetFloat(p)!=0; }
API double alGetDouble(int p) { return alGetFloat(p); }
#define GET_GLOBAL_VECTOR(T,name) \
    API void alGet##name##v(int p,T *v) { if (!v) fail(INVALID_VALUE); else *v=alGet##name(p); }
GET_GLOBAL_VECTOR(int,Integer)
GET_GLOBAL_VECTOR(boolean,Boolean)
GET_GLOBAL_VECTOR(float,Float)
GET_GLOBAL_VECTOR(double,Double)
#undef GET_GLOBAL_VECTOR

struct token { const char *name; unsigned value; };
static int find_enum(const struct token *list,const char *name)
{
    for (const struct token *t=list;t->name;++t) if (equal(name,t->name)) return t->value;
    return 0;
}
API int alGetEnumValue(const char *name)
{
    static const struct token list[]={
        {"AL_FALSE",0},{"AL_TRUE",1},{"AL_NONE",0},{"AL_SOURCE_RELATIVE",0x202},
        {"AL_CONE_INNER_ANGLE",0x1001},{"AL_CONE_OUTER_ANGLE",0x1002},{"AL_PITCH",0x1003},
        {"AL_POSITION",0x1004},{"AL_DIRECTION",0x1005},{"AL_VELOCITY",0x1006},
        {"AL_LOOPING",0x1007},{"AL_BUFFER",0x1009},{"AL_GAIN",0x100a},{"AL_MIN_GAIN",0x100d},
        {"AL_MAX_GAIN",0x100e},{"AL_ORIENTATION",0x100f},{"AL_SOURCE_STATE",0x1010},
        {"AL_INITIAL",0x1011},{"AL_PLAYING",0x1012},{"AL_PAUSED",0x1013},{"AL_STOPPED",0x1014},
        {"AL_BUFFERS_QUEUED",0x1015},{"AL_BUFFERS_PROCESSED",0x1016},
        {"AL_REFERENCE_DISTANCE",0x1020},{"AL_ROLLOFF_FACTOR",0x1021},{"AL_CONE_OUTER_GAIN",0x1022},
        {"AL_MAX_DISTANCE",0x1023},{"AL_SEC_OFFSET",0x1024},{"AL_SAMPLE_OFFSET",0x1025},
        {"AL_BYTE_OFFSET",0x1026},{"AL_SOURCE_TYPE",0x1027},{"AL_STATIC",0x1028},
        {"AL_STREAMING",0x1029},{"AL_UNDETERMINED",0x1030},
        {"AL_FORMAT_MONO8",0x1100},{"AL_FORMAT_MONO16",0x1101},{"AL_FORMAT_STEREO8",0x1102},
        {"AL_FORMAT_STEREO16",0x1103},{"AL_FREQUENCY",0x2001},{"AL_BITS",0x2002},
        {"AL_CHANNELS",0x2003},{"AL_SIZE",0x2004},{"AL_NO_ERROR",0},{"AL_INVALID_NAME",0xa001},
        {"AL_INVALID_ENUM",0xa002},{"AL_INVALID_VALUE",0xa003},{"AL_INVALID_OPERATION",0xa004},
        {"AL_OUT_OF_MEMORY",0xa005},{"AL_VENDOR",0xb001},{"AL_VERSION",0xb002},
        {"AL_RENDERER",0xb003},{"AL_EXTENSIONS",0xb004},{"AL_DOPPLER_FACTOR",0xc000},
        {"AL_DOPPLER_VELOCITY",0xc001},{"AL_SPEED_OF_SOUND",0xc003},{"AL_DISTANCE_MODEL",0xd000},
        {"AL_INVERSE_DISTANCE",0xd001},{"AL_INVERSE_DISTANCE_CLAMPED",0xd002},
        {"AL_LINEAR_DISTANCE",0xd003},{"AL_LINEAR_DISTANCE_CLAMPED",0xd004},
        {"AL_EXPONENT_DISTANCE",0xd005},{"AL_EXPONENT_DISTANCE_CLAMPED",0xd006},{0}
    };
    return find_enum(list,name);
}
API int alcGetEnumValue(Device *dev,const char *name)
{
    static const struct token list[]={
        {"ALC_FALSE",0},{"ALC_TRUE",1},{"ALC_MAJOR_VERSION",0x1000},{"ALC_MINOR_VERSION",0x1001},
        {"ALC_ATTRIBUTES_SIZE",0x1002},{"ALC_ALL_ATTRIBUTES",0x1003},
        {"ALC_DEFAULT_DEVICE_SPECIFIER",0x1004},{"ALC_DEVICE_SPECIFIER",0x1005},
        {"ALC_EXTENSIONS",0x1006},{"ALC_FREQUENCY",0x1007},{"ALC_REFRESH",0x1008},
        {"ALC_SYNC",0x1009},{"ALC_MONO_SOURCES",0x100a},{"ALC_STEREO_SOURCES",0x100b},
        {"ALC_DEFAULT_ALL_DEVICES_SPECIFIER",0x1012},{"ALC_ALL_DEVICES_SPECIFIER",0x1013},
        {"ALC_NO_ERROR",0},{"ALC_INVALID_DEVICE",0xa001},{"ALC_INVALID_CONTEXT",0xa002},
        {"ALC_INVALID_ENUM",0xa003},{"ALC_INVALID_VALUE",0xa004},{"ALC_OUT_OF_MEMORY",0xa005},{0}
    };
    return find_enum(list,name);
}
