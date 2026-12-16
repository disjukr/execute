/* SPDX-License-Identifier: LGPL-2.1-or-later
 * WGL window driver and OpenGL immediate mode. Map GL's column vectors to
 * the shared renderer at draw time so matrix stacks retain GL semantics. */
#define COBJMACROS
#define _GDI32_
#include <windows.h>
#include <intrin.h>
#include <stdint.h>
#include <GL/gl.h>
#include "legacy-device.h"

__declspec(dllimport) INT WINAPI ExecuteWindowPixelFormat(HDC,INT);
__declspec(dllimport) double __cdecl sin(double);
__declspec(dllimport) double __cdecl cos(double);
__declspec(dllimport) double __cdecl sqrt(double);
INT WINAPI wglDescribePixelFormat(HDC dc,INT index,UINT size,PIXELFORMATDESCRIPTOR *out)
{
    const PIXELFORMATDESCRIPTOR format={.nSize=sizeof(format),.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|
        PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,.iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cRedBits=8,.cRedShift=16,
        .cGreenBits=8,.cGreenShift=8,.cBlueBits=8,.cAlphaBits=8,.cAlphaShift=24,.cDepthBits=24,
        .cStencilBits=8,.iLayerType=PFD_MAIN_PLANE};
    if (GetObjectType(dc)!=OBJ_DC) return 0;
    if (!out) return 1;
    if (index!=1 || size<sizeof(format)) { SetLastError(ERROR_INVALID_PIXEL_FORMAT); return 0; }
    *out=format;
    return 1;
}
#define TRACE(...)
#include "wine-wgl-format.inc"
#undef TRACE
INT WINAPI wglGetPixelFormat(HDC dc) { return ExecuteWindowPixelFormat(dc,0); }
BOOL WINAPI wglSetPixelFormat(HDC dc,INT format,const PIXELFORMATDESCRIPTOR *desc)
{
    if (format==1 && ExecuteWindowPixelFormat(dc,format)==format) return TRUE;
    SetLastError(ERROR_INVALID_PIXEL_FORMAT);
    return FALSE;
}

struct vertex { GLfloat x,y,z; DWORD argb; };
struct matrix { GLfloat v[16]; };
static const struct matrix identity={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
struct stack { struct matrix m[32]; UINT level; };
struct context {
    struct context *next;
    HDC dc;
    HWND hwnd;
    DWORD owner;
    IUnknown *device,*staging,*event;
    UINT alignment,row_length,skip_rows,skip_pixels;
    struct stack model,projection,*active;
    GLenum error,mode;
    BOOL drawing,depth,cull,write;
    DWORD color,clear,func,stencil;
    GLfloat clear_z;
    struct { GLint x,y; GLsizei width,height; } viewport;
    UINT width,height;
    struct vertex *vertices;
    UINT count,capacity;
};
static SRWLOCK lock;
static struct context *contexts;
static DWORD slot=TLS_OUT_OF_INDEXES;
static struct context *current(void)
{ return slot==TLS_OUT_OF_INDEXES ? NULL : TlsGetValue(slot); }
static void error(struct context *c,GLenum value)
{ if (c && !c->error) c->error=value; }
static struct context *outside(void)
{
    struct context *c=current();
    if (c && c->drawing) { error(c,GL_INVALID_OPERATION); return NULL; }
    return c;
}
static struct context **find(HGLRC handle)
{
    struct context **pos=&contexts;
    while (*pos && (HGLRC)*pos!=handle) pos=&(*pos)->next;
    return pos;
}
HGLRC WINAPI wglCreateContext(HDC dc)
{
    HWND hwnd=WindowFromDC(dc);
    RECT r;
    if (!hwnd || wglGetPixelFormat(dc)!=1 || !GetClientRect(hwnd,&r) || r.right<=0 || r.bottom<=0) {
        SetLastError(ERROR_INVALID_PIXEL_FORMAT);
        return NULL;
    }
    struct context *c=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*c));
    if (!c) return NULL;
    IUnknown *factory=legacy_factory();
    struct legacy_swap s={.width=r.right,.height=r.bottom,.format=21,.count=1,.effect=1,
        .window=hwnd,.windowed=TRUE,.depth=TRUE,.depth_format=75,.interval=0x80000000};
    HRESULT hr=factory ? legacy_create(factory,0,1,hwnd,0x40,&s,&c->device) : E_FAIL;
    if (factory) IUnknown_Release(factory);
    if (FAILED(hr)) { HeapFree(GetProcessHeap(),0,c); return NULL; }
    c->hwnd=hwnd;
    c->alignment=4;
    c->color=0xffffffff;
    c->model.m[0]=c->projection.m[0]=identity;
    c->active=&c->model;
    c->write=TRUE;
    c->func=2;
    c->clear_z=1.f;
    c->width=c->viewport.width=s.width;
    c->height=c->viewport.height=s.height;
    DWORD layout=0x42,off=0;
    legacy_layout(c->device,TRUE,&layout);
    legacy_render_state(c->device,TRUE,137,&off); /* D3DRS_LIGHTING */
    AcquireSRWLockExclusive(&lock);
    if (slot==TLS_OUT_OF_INDEXES) slot=TlsAlloc();
    if (slot==TLS_OUT_OF_INDEXES) {
        ReleaseSRWLockExclusive(&lock);
        IUnknown_Release(c->device);
        HeapFree(GetProcessHeap(),0,c);
        return NULL;
    }
    c->next=contexts;
    contexts=c;
    ReleaseSRWLockExclusive(&lock);
    return (HGLRC)c;
}
BOOL WINAPI wglMakeCurrent(HDC dc,HGLRC handle)
{
    struct context *old=current();
    HWND hwnd=handle ? WindowFromDC(dc) : NULL;
    AcquireSRWLockExclusive(&lock);
    struct context *c=handle ? *find(handle) : NULL;
    if (handle && (!c || c->hwnd!=hwnd || (c->owner && c!=old))) {
        ReleaseSRWLockExclusive(&lock);
        SetLastError(c ? ERROR_BUSY : ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (slot!=TLS_OUT_OF_INDEXES && !TlsSetValue(slot,c)) { ReleaseSRWLockExclusive(&lock); return FALSE; }
    if (old) { old->owner=0; old->dc=NULL; }
    if (c) { c->owner=GetCurrentThreadId(); c->dc=dc; }
    ReleaseSRWLockExclusive(&lock);
    return TRUE;
}
BOOL WINAPI wglDeleteContext(HGLRC handle)
{
    AcquireSRWLockExclusive(&lock);
    struct context **link=find(handle),*c=*link;
    if (!c || (c->owner && c!=current())) {
        ReleaseSRWLockExclusive(&lock);
        SetLastError(c ? ERROR_BUSY : ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (c->owner) TlsSetValue(slot,NULL);
    *link=c->next;
    ReleaseSRWLockExclusive(&lock);
    if (c->staging) IUnknown_Release(c->staging);
    if (c->event) IUnknown_Release(c->event);
    IUnknown_Release(c->device);
    if (c->vertices) HeapFree(GetProcessHeap(),0,c->vertices);
    HeapFree(GetProcessHeap(),0,c);
    return TRUE;
}
HGLRC WINAPI wglGetCurrentContext(void) { return (HGLRC)current(); }
HDC WINAPI wglGetCurrentDC(void) { struct context *c=current(); return c ? c->dc : NULL; }
PROC WINAPI wglGetProcAddress(LPCSTR name)
{
    /* No extensions are advertised. Core 1.1 symbols are PE exports. */
    SetLastError(ERROR_PROC_NOT_FOUND);
    return NULL;
}
BOOL WINAPI wglSwapBuffers(HDC dc)
{
    struct context *c=outside();
    if (!c || c->hwnd!=WindowFromDC(dc)) return FALSE;
    return SUCCEEDED(legacy_present(c->device,NULL,NULL,c->hwnd,NULL));
}
GLenum APIENTRY glGetError(void)
{
    struct context *c=outside();
    if (!c) return GL_NO_ERROR;
    GLenum value=c->error;
    c->error=GL_NO_ERROR;
    return value;
}
const GLubyte *APIENTRY glGetString(GLenum name)
{
    struct context *c=outside();
    if (!c) return NULL;
    switch(name) {
    case GL_VENDOR: return (const GLubyte *)"Execute";
    case GL_RENDERER: return (const GLubyte *)"Execute WebGL2";
    case GL_VERSION: return (const GLubyte *)"1.1 Execute";
    case GL_EXTENSIONS: return (const GLubyte *)"";
    default: error(c,GL_INVALID_ENUM); return NULL;
    }
}
static GLfloat clamp(GLfloat value) { return value>=1 ? 1 : value>0 ? value : 0; }
static DWORD channel(GLfloat v) { return (DWORD)(255*clamp(v)+0.5f); }
static DWORD argb(GLfloat r,GLfloat g,GLfloat b,GLfloat a)
{ return (channel(a)<<24)|(channel(r)<<16)|(channel(g)<<8)|channel(b); }
void APIENTRY glClearColor(GLfloat r,GLfloat g,GLfloat b,GLfloat a)
{ struct context *c=outside(); if (c) c->clear=argb(r,g,b,a); }
void APIENTRY glClearDepth(GLdouble z) { struct context *c=outside(); if (c) c->clear_z=clamp(z); }
void APIENTRY glClearStencil(GLint s) { struct context *c=outside(); if (c) c->stencil=s; }
void APIENTRY glClear(GLbitfield mask)
{
    struct context *c=outside();
    if (!c) return;
    if (mask&~(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT)) {
        error(c,GL_INVALID_VALUE);
        return;
    }
    DWORD flags=(mask&GL_COLOR_BUFFER_BIT ? 1 : 0)|(c->write && (mask&GL_DEPTH_BUFFER_BIT) ? 2 : 0)|
        (mask&GL_STENCIL_BUFFER_BIT ? 4 : 0);
    if (flags && FAILED(legacy_clear(c->device,0,NULL,flags,c->clear,c->clear_z,c->stencil)))
        error(c,GL_INVALID_OPERATION);
}
static void set_cap(GLenum cap,BOOL enable)
{
    struct context *c=outside();
    if (!c) return;
    if (cap==GL_DEPTH_TEST) c->depth=enable;
    else if (cap==GL_CULL_FACE) c->cull=enable;
    else error(c,GL_INVALID_ENUM);
}
void APIENTRY glEnable(GLenum cap) { set_cap(cap,TRUE); }
void APIENTRY glDisable(GLenum cap) { set_cap(cap,FALSE); }
void APIENTRY glDepthMask(GLboolean b) { struct context *c=outside(); if (c) c->write=!!b; }
void APIENTRY glDepthFunc(GLenum f)
{
    struct context *c=outside();
    if (!c) return;
    if (f<GL_NEVER || f>GL_ALWAYS) error(c,GL_INVALID_ENUM);
    else c->func=f-GL_NEVER+1;
}
void APIENTRY glViewport(GLint x,GLint y,GLsizei width,GLsizei height)
{
    struct context *c=outside();
    if (!c) return;
    if (width<0 || height<0) { error(c,GL_INVALID_VALUE); return; }
    c->viewport.x=x; c->viewport.y=y;
    c->viewport.width=width; c->viewport.height=height;
}
static struct matrix *matrix(struct context *c)
{ return &c->active->m[c->active->level]; }
static void multiply(struct matrix *a,const float *b)
{
    struct matrix out;
    for (UINT i=0;i<4;i++) for (UINT j=0;j<4;j++) {
        float sum=0;
        for (UINT k=0;k<4;k++) sum+=a->v[k*4+j]*b[i*4+k];
        out.v[i*4+j]=sum;
    }
    *a=out;
}
void APIENTRY glMatrixMode(GLenum mode)
{
    struct context *c=outside();
    if (!c) return;
    if (mode==GL_MODELVIEW) c->active=&c->model;
    else if (mode==GL_PROJECTION) c->active=&c->projection;
    else error(c,GL_INVALID_ENUM);
}
void APIENTRY glLoadIdentity(void) { struct context *c=outside(); if (c) *matrix(c)=identity; }
void APIENTRY glLoadMatrixf(const GLfloat *m)
{ struct context *c=outside(); if (c) __movsb((BYTE *)matrix(c)->v,(const BYTE *)m,64); }
void APIENTRY glMultMatrixf(const GLfloat *m)
{ struct context *c=outside(); if (c) multiply(matrix(c),m); }
void APIENTRY glPushMatrix(void)
{
    struct context *c=outside();
    if (!c) return;
    if (c->active->level+1>=ARRAYSIZE(c->active->m)) { error(c,GL_STACK_OVERFLOW); return; }
    c->active->m[c->active->level+1]=*matrix(c);
    c->active->level++;
}
void APIENTRY glPopMatrix(void)
{
    struct context *c=outside();
    if (!c) return;
    if (!c->active->level) error(c,GL_STACK_UNDERFLOW);
    else c->active->level--;
}
void APIENTRY glTranslatef(GLfloat x,GLfloat y,GLfloat z)
{ glMultMatrixf((float[]){1,0,0,0,0,1,0,0,0,0,1,0,x,y,z,1}); }
void APIENTRY glScalef(GLfloat x,GLfloat y,GLfloat z)
{ glMultMatrixf((float[]){x,0,0,0,0,y,0,0,0,0,z,0,0,0,0,1}); }
void APIENTRY glRotatef(GLfloat angle,GLfloat x,GLfloat y,GLfloat z)
{
    double len=sqrt((double)x*x+(double)y*y+(double)z*z);
    if (!len) return;
    x/=len; y/=len; z/=len;
    double radians=angle*0.017453292519943295;
    float s=sin(radians),c=cos(radians),t=1-c;
    glMultMatrixf((float[]){t*x*x+c,t*x*y+z*s,t*x*z-y*s,0,
                            t*x*y-z*s,t*y*y+c,t*y*z+x*s,0,
                            t*x*z+y*s,t*y*z-x*s,t*z*z+c,0,0,0,0,1});
}
void APIENTRY glFrustum(GLdouble l,GLdouble r,GLdouble b,GLdouble t,GLdouble n,GLdouble f)
{
    if (l==r || b==t || n==f || n<=0 || f<=0) { error(outside(),GL_INVALID_VALUE); return; }
    glMultMatrixf((float[]){2*n/(r-l),0,0,0,0,2*n/(t-b),0,0,(r+l)/(r-l),(t+b)/(t-b),
                            -(f+n)/(f-n),-1,0,0,-2*f*n/(f-n),0});
}
void APIENTRY glOrtho(GLdouble l,GLdouble r,GLdouble b,GLdouble t,GLdouble n,GLdouble f)
{
    if (l==r || b==t || n==f) { error(outside(),GL_INVALID_VALUE); return; }
    glMultMatrixf((float[]){2/(r-l),0,0,0,0,2/(t-b),0,0,0,0,-2/(f-n),0,
                            -(r+l)/(r-l),-(t+b)/(t-b),-(f+n)/(f-n),1});
}

void APIENTRY glColor4f(GLfloat r,GLfloat g,GLfloat b,GLfloat a)
{ struct context *c=current(); if (c) c->color=argb(r,g,b,a); }
void APIENTRY glColor3f(GLfloat r,GLfloat g,GLfloat b) { glColor4f(r,g,b,1); }
void APIENTRY glColor3fv(const GLfloat *rgb) { glColor3f(rgb[0],rgb[1],rgb[2]); }
void APIENTRY glColor4fv(const GLfloat *rgb) { glColor4f(rgb[0],rgb[1],rgb[2],rgb[3]); }
void APIENTRY glColor4ub(GLubyte r,GLubyte g,GLubyte b,GLubyte a)
{ struct context *c=current(); if (c) c->color=((DWORD)a<<24)|((DWORD)r<<16)|((DWORD)g<<8)|b; }
void APIENTRY glColor3ub(GLubyte r,GLubyte g,GLubyte b) { glColor4ub(r,g,b,255); }
void APIENTRY glBegin(GLenum mode)
{
    struct context *c=outside();
    if (!c) return;
    if (mode!=GL_TRIANGLES && mode!=GL_TRIANGLE_FAN && mode!=GL_TRIANGLE_STRIP &&
        mode!=GL_QUADS && mode!=GL_POLYGON) { error(c,GL_INVALID_ENUM); return; }
    c->mode=mode;
    c->drawing=TRUE;
    c->count=0;
}
void APIENTRY glVertex3f(GLfloat x,GLfloat y,GLfloat z)
{
    struct context *c=current();
    if (!c || !c->drawing) { error(c,GL_INVALID_OPERATION); return; }
    if (c->count+3>c->capacity) {
        UINT capacity=c->capacity ? c->capacity*2 : 128;
        if (capacity>65536) { error(c,GL_OUT_OF_MEMORY); return; }
        SIZE_T bytes=capacity*sizeof(*c->vertices);
        void *p=c->vertices ? HeapReAlloc(GetProcessHeap(),0,c->vertices,bytes) : HeapAlloc(GetProcessHeap(),0,bytes);
        if (!p) { error(c,GL_OUT_OF_MEMORY); return; }
        c->vertices=p;
        c->capacity=capacity;
    }
    if (c->mode==GL_QUADS && c->count%6==3) {
        c->vertices[c->count]=c->vertices[c->count-3];
        c->vertices[c->count+1]=c->vertices[c->count-1];
        c->count+=2;
    }
    c->vertices[c->count++]=(struct vertex){x,y,z,c->color};
}
void APIENTRY glVertex3fv(const GLfloat *v) { glVertex3f(v[0],v[1],v[2]); }
void APIENTRY glVertex2f(GLfloat x,GLfloat y) { glVertex3f(x,y,0); }
void APIENTRY glVertex2fv(const GLfloat *v) { glVertex3f(v[0],v[1],0); }
void APIENTRY glEnd(void)
{
    struct context *c=current();
    if (!c || !c->drawing) { error(c,GL_INVALID_OPERATION); return; }
    c->drawing=FALSE;
    if (!c->viewport.width || !c->viewport.height || c->count<3) return;
    UINT type=c->mode==GL_TRIANGLE_STRIP ? 5 : c->mode==GL_TRIANGLE_FAN || c->mode==GL_POLYGON ? 6 : 4;
    UINT count=c->mode==GL_QUADS ? c->count/6*2 : type==4 ? c->count/3 : c->count-2;
    if (!count) return;
    struct matrix projection=c->projection.m[c->projection.level];
    /* A GL viewport may extend outside the drawable. Intersect the hardware
     * viewport with the target and keep the original scale and origin in the
     * projection. Also convert pixel centers and depth from [-w,w] to [0,w]. */
    INT64 x=c->viewport.x,y=c->viewport.y,w0=c->viewport.width,h0=c->viewport.height;
    INT64 l=max(x,0),b=max(y,0),r=min(x+w0,c->width),t=min(y+h0,c->height);
    if (r<=l || t<=b) return;
    struct { DWORD x,y,width,height; GLfloat zmin,zmax; } vp={l,c->height-t,r-l,t-b,0,1};
    for (UINT i=0;i<16;i+=4) {
        float w=projection.v[i+3];
        projection.v[i]=(projection.v[i]*w0+w*(2*x+w0-l-r-1))/vp.width;
        projection.v[i+1]=(projection.v[i+1]*h0+w*(2*y+h0-t-b+1))/vp.height;
        projection.v[i+2]=(projection.v[i+2]+w)*.5f;
    }
    DWORD depth=c->depth,write=c->write,cull=c->cull ? 2 : 1;
    IUnknown *dev=c->device;
    if (FAILED(legacy_transform(dev,TRUE,256,&c->model.m[c->model.level])) ||
        FAILED(legacy_transform(dev,TRUE,3,&projection)) ||
        FAILED(legacy_render_state(dev,TRUE,7,&depth)) || FAILED(legacy_render_state(dev,TRUE,14,&write)) ||
        FAILED(legacy_render_state(dev,TRUE,22,&cull)) || FAILED(legacy_render_state(dev,TRUE,23,&c->func)) ||
        FAILED(legacy_viewport(dev,TRUE,&vp)) || FAILED(legacy_begin(dev))) {
        error(c,GL_INVALID_OPERATION);
        return;
    }
    HRESULT hr=legacy_draw(dev,type,count,c->vertices,sizeof(*c->vertices));
    if (FAILED(legacy_end(dev)) || FAILED(hr)) error(c,GL_INVALID_OPERATION);
}
/* Draws have already been submitted synchronously by glEnd. */
void APIENTRY glFlush(void) { outside(); }
void APIENTRY glFinish(void)
{
    struct context *c=outside();
    if (c && FAILED(legacy_finish(c->device,&c->event))) error(c,GL_INVALID_OPERATION);
}
void APIENTRY glPixelStorei(GLenum pname,GLint value)
{
    struct context *c=outside();
    if (!c) return;
    switch (pname) {
        case GL_PACK_ALIGNMENT:
            if (value!=1 && value!=2 && value!=4 && value!=8) break;
            c->alignment=value;
            return;
        case GL_PACK_ROW_LENGTH: if (value<0) break; c->row_length=value; return;
        case GL_PACK_SKIP_ROWS: if (value<0) break; c->skip_rows=value; return;
        case GL_PACK_SKIP_PIXELS: if (value<0) break; c->skip_pixels=value; return;
        default: error(c,GL_INVALID_ENUM); return;
    }
    error(c,GL_INVALID_VALUE);
}

void APIENTRY glReadPixels(GLint x,GLint y,GLsizei width,GLsizei height,
                           GLenum format,GLenum type,GLvoid *pixels)
{
    struct context *c=outside();
    if (!c) return;
    if (width<0 || height<0) { error(c,GL_INVALID_VALUE); return; }
    if (type!=GL_UNSIGNED_BYTE || (format!=GL_RGB && format!=GL_RGBA &&
        format!=GL_BGR_EXT && format!=GL_BGRA_EXT)) { error(c,GL_INVALID_ENUM); return; }
    if (!width || !height) return;
    if (!pixels) { error(c,GL_INVALID_OPERATION); return; }
    /* GL's lower left origin is opposite to the top-down D3D9 lock. Keep
     * the requested row layout even if the read straddles the drawable. */
    GLint left=max(0,x),bottom=max(0,y);
    GLint right=min((LONGLONG)x+width,c->width),top=min((LONGLONG)y+height,c->height);
    if (right<=left || top<=bottom) return;
    SIZE_T bytes=format==GL_RGB || format==GL_BGR_EXT ? 3 : 4;
    SIZE_T pitch=(bytes*(c->row_length ? c->row_length : width)+c->alignment-1)&-(SIZE_T)c->alignment;
    SIZE_T dx=(SIZE_T)c->skip_pixels+left-x,dy=(SIZE_T)c->skip_rows+bottom-y;
    SIZE_T available=UINTPTR_MAX-(UINT_PTR)pixels;
    if ((dx+right-left)*bytes>available || dy+top-bottom-1>(available-(dx+right-left)*bytes)/pitch) {
        error(c,GL_INVALID_VALUE);
        return;
    }
    RECT region={left,c->height-top,right,c->height-bottom};
    struct legacy_lock read;
    if (FAILED(legacy_read_frame(c->device,&c->staging,&region,&read))) {
        error(c,GL_INVALID_OPERATION);
        return;
    }
    UINT n=right-left;
    for (GLint row=bottom;row<top;++row) {
        const BYTE *src=(const BYTE *)read.bits+(top-row-1)*read.pitch;
        BYTE *dst=(BYTE *)pixels+(dy+row-bottom)*pitch+dx*bytes;
        if (format==GL_BGRA_EXT) __movsb(dst,src,4*n);
        else if (format==GL_RGBA) {
            for (UINT i=0;i<n;++i) {
                DWORD p=((const DWORD *)src)[i];
                DWORD rgba=(p&0xff00ff00)|((p&255)<<16)|((p>>16)&255);
                __builtin_memcpy(dst+4*i,&rgba,4);
            }
        } else {
            UINT red=format==GL_RGB ? 2 : 0;
            for (UINT i=0;i<n;++i) {
                dst[3*i]=src[4*i+red];
                dst[3*i+1]=src[4*i+1];
                dst[3*i+2]=src[4*i+2-red];
            }
        }
    }
    if (FAILED(legacy_unlock(c->staging))) error(c,GL_INVALID_OPERATION);
}
