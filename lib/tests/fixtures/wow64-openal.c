/* Exercise the cdecl interface, including the x87 floating-point return
 * convention and guest buffers that are larger than a single page. */
#include <windows.h>
typedef unsigned char boolean;
void *alcOpenDevice(const char *);
boolean alcCloseDevice(void *);
void *alcCreateContext(void *,const int *);
boolean alcMakeContextCurrent(void *);
void *alcGetCurrentContext(void);
void *alcGetContextsDevice(void *);
void alcDestroyContext(void *);
int alcGetError(void *);
const char *alcGetString(void *,int);
boolean alcIsExtensionPresent(void *,const char *);
void alcGetIntegerv(void *,int,int,int *);
void alcSuspendContext(void *);
void alcProcessContext(void *);
int alGetError(void);
int alGetEnumValue(const char *);
FARPROC alGetProcAddress(const char *);
void alGenBuffers(int,unsigned *);
void alGenSources(int,unsigned *);
void alDeleteBuffers(int,const unsigned *);
void alDeleteSources(int,const unsigned *);
boolean alIsSource(unsigned);
boolean alIsBuffer(unsigned);
void alSourcei(unsigned,int,int);
void alSourcef(unsigned,int,float);
void alSourcefv(unsigned,int,const float *);
void alSource3f(unsigned,int,float,float,float);
void alGetSource3f(unsigned,int,float *,float *,float *);
void alGetSourcef(unsigned,int,float *);
void alGetSourcei(unsigned,int,int *);
void alBufferData(unsigned,int,const void *,int,int);
void alGetBufferi(unsigned,int,int *);
void alSourceQueueBuffers(unsigned,int,const unsigned *);
void alSourceUnqueueBuffers(unsigned,int,unsigned *);
void alSourcePlay(unsigned);
void alSourceStop(unsigned);
void alSourcePause(unsigned);
void alSourceRewind(unsigned);
void alDopplerFactor(float);
float alGetFloat(int);
void alListenerfv(int,const float *);
void alGetListenerfv(int,float *);

static short pcm[12000];
enum { PITCH=0x1003,POSITION=0x1004,LOOP=0x1007,BUFFER=0x1009,GAIN=0x100a,ORIENTATION=0x100f,
    STATE=0x1010,INITIAL,PLAYING,PAUSED,STOPPED,QUEUED,PROCESSED };
static int get(unsigned id,int param)
{
    int value=-1;
    alGetSourcei(id,param,&value);
    if (alGetError()) ExitProcess(30);
    return value;
}
void start(void)
{
    if (alcOpenDevice("not-an-output") || alcGetError(NULL)!=0xa001 || alcGetError(NULL)) ExitProcess(1);
    const char *name=alcGetString(NULL,0x1004);
    if (!name || !*name || !alcIsExtensionPresent(NULL,"ALC_ENUMERATION_EXT")) ExitProcess(2);
    void *dev=alcOpenDevice(name);
    int attrs[]={0x1007,44100,0};
    void *ctx=alcCreateContext(dev,attrs);
    if (!dev || !ctx || !alcMakeContextCurrent(ctx) || alcGetCurrentContext()!=ctx ||
        alcGetContextsDevice(ctx)!=dev || alcGetError(dev)) ExitProcess(3);
    int size,values[16];
    alcGetIntegerv(dev,0x1002,1,&size);
    alcGetIntegerv(dev,0x1003,16,values);
    if (alcGetError(dev) || size<3 || size>16 || values[size-1] || values[0]!=0x1007) ExitProcess(4);
    if (!alGetProcAddress("alSourcePlay") || alGetProcAddress("not-an-AL-function") ||
        alGetEnumValue("AL_BUFFERS_PROCESSED")!=PROCESSED) ExitProcess(5);
    alDopplerFactor(0.75f);
    if (alGetFloat(0xc000)!=0.75f || alGetError()) ExitProcess(6);
    float orientation[]={1,0,0,0,1,0},result[6];
    alListenerfv(ORIENTATION,orientation);
    alGetListenerfv(ORIENTATION,result);
    for (unsigned i=0;i<6;i++) if (orientation[i]!=result[i]) ExitProcess(7);
    unsigned buffers[2],id;
    alGenBuffers(2,buffers);
    alGenSources(1,&id);
    if (!id || !buffers[0] || !buffers[1] || !alIsSource(id) || !alIsBuffer(buffers[1]) ||
        alGetError() || get(id,STATE)!=INITIAL) ExitProcess(8);
    for (int n=0;n<2;n++) alBufferData(buffers[n],0x1101,pcm,sizeof(pcm),12000);
    alGetBufferi(buffers[0],0x2004,&size);
    if (size!=sizeof(pcm) || alGetError()) ExitProcess(9);
    alSourcei(id,BUFFER,buffers[0]);
    alSourcei(id,LOOP,1);
    alSourcef(id,GAIN,0.5f);
    alSource3f(id,POSITION,-2.5f,0.5f,1.5f);
    float x,y,z,v;
    alGetSourcef(id,GAIN,&v);
    alGetSource3f(id,POSITION,&x,&y,&z);
    if (v!=0.5f || x!=-2.5f || y!=0.5f || z!=1.5f || alGetError()) ExitProcess(10);
    /* The first failure wins across vector setters and local validation. */
    alSource3f(0,POSITION,1.f,2.f,3.f);
    alSource3f(id,GAIN,0.f,0.f,0.f);
    if (alGetError()!=0xa001 || alGetError()) ExitProcess(31);
    alSource3f(id,GAIN,0.f,0.f,0.f);
    alSource3f(0,POSITION,1.f,2.f,3.f);
    if (alGetError()!=0xa002 || alGetError()) ExitProcess(32);
    for (int i=0;i<70;i++) alSource3f(id,POSITION,(float)i,0.f,0.f);
    alGetSource3f(id,POSITION,&x,&y,&z);
    if (x!=69.f || y!=0.f || z!=0.f || alGetError()) ExitProcess(33);
    alSource3f(id,POSITION,-2.5f,0.5f,1.5f);
    /* A scalar hit must not hide a change made through another setter. */
    alSourcef(id,GAIN,0.5f);
    void *other=alcCreateContext(dev,NULL);
    unsigned second=0;
    if (!other || !alcMakeContextCurrent(other)) ExitProcess(24);
    alGenSources(1,&second);
    alSourcef(second,GAIN,0.5f);
    alGetSourcef(second,GAIN,&v);
    if (v!=0.5f || alGetError()) ExitProcess(25);
    if (!alcMakeContextCurrent(ctx)) ExitProcess(26);
    alcDestroyContext(other);
    alSourcei(id,GAIN,1);
    alSourcef(id,GAIN,0.5f);
    alGetSourcef(id,GAIN,&v);
    if (v!=0.5f || alGetError()) ExitProcess(19);
    alSourcef(id,PITCH,1.f);
    alSourcefv(id,PITCH,(float[]){2.f});
    alSourcef(id,PITCH,1.f);
    alGetSourcef(id,PITCH,&v);
    if (v!=1.f || alGetError()) ExitProcess(20);
    for (int i=0;i<2;i++) {
        alSourcef(id,PITCH,0.f);
        alSourcef(id,PITCH,1.f);
        if (alGetError()!=0xa003 || alGetError()) ExitProcess(21);
    }
    alSourcePlay(id);
    if (get(id,STATE)!=PLAYING || get(id,BUFFER)!=buffers[0]) ExitProcess(11);
    alDeleteBuffers(1,buffers);
    alSourcei(id,LOOP,3);
    if (alGetError()!=0xa004 || alGetError()) ExitProcess(12);
    alSourcePause(id);
    if (get(id,STATE)!=PAUSED) ExitProcess(13);
    alSourcePlay(id);
    alSourceStop(id);
    alSourcei(id,LOOP,0);
    alSourcei(id,BUFFER,0);
    alSourceRewind(id);
    alSourceQueueBuffers(id,2,buffers);
    alcSuspendContext(ctx);
    alSourcePlay(id);
    if (get(id,STATE)!=PLAYING || get(id,QUEUED)!=2 || get(id,PROCESSED)) ExitProcess(14);
    alcProcessContext(ctx);
    alSourceStop(id);
    if (get(id,STATE)!=STOPPED || get(id,PROCESSED)!=2) ExitProcess(15);
    unsigned released[2];
    alSourceUnqueueBuffers(id,2,released);
    if (released[0]!=buffers[0] || released[1]!=buffers[1] || get(id,QUEUED)) ExitProcess(16);
    alDeleteSources(1,&id);
    alDeleteBuffers(2,buffers);
    if (alIsSource(id) || alIsBuffer(buffers[0]) || alGetError()) ExitProcess(17);
    alSourcef(id,GAIN,0.5f);
    if (alGetError()!=0xa001) ExitProcess(22);
    alcMakeContextCurrent(NULL);
    alSourcef(id,PITCH,1.f);
    if (alGetError()!=0xa004) ExitProcess(23);
    alcDestroyContext(ctx);
    if (!alcCloseDevice(dev)) ExitProcess(18);
    ExitProcess(42);
}
