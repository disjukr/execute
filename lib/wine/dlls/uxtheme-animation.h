/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Visual styles keep storyboard and timing data in AMAP. Read the connected
 * desktop's style as resources, never as executable guest code. The rest of
 * the compact desktop still draws classic controls. */
enum animation_class { THEME_ANIMATIONS, THEME_TIMING, THEME_CLASSES };
/* Native OpenThemeDataForDpi accepts 0 through 480 inclusive. Zero shares
 * the default handle even when the desktop itself is running at 96 DPI. */
enum { THEME_MAX_DPI=480, THEME_SLOTS=(THEME_MAX_DPI+1)*THEME_CLASSES };
static struct {
    HTHEME handle;
    ULONG refs;
} animation_handles[THEME_SLOTS];
static ULONG_PTR animation_serial;
static SRWLOCK animation_lock=SRWLOCK_INIT;
static INIT_ONCE animation_once=INIT_ONCE_STATIC_INIT;
static const DWORD *animation_map;
static DWORD animation_length;

static BOOL CALLBACK load_animations(INIT_ONCE *once,void *arg,void **context)
{
    static const WCHAR key[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\ThemeManager";
    WCHAR path[MAX_PATH],enabled[4];
    DWORD size=sizeof(enabled);
    if (RegGetValueW(HKEY_CURRENT_USER,key,L"ThemeActive",RRF_RT_REG_SZ,NULL,enabled,&size) ||
        size<2*sizeof(WCHAR) || enabled[0]!='1' || enabled[1]) return FALSE;
    size=sizeof(path);
    if (RegGetValueW(HKEY_CURRENT_USER,key,L"DllName",RRF_RT_REG_SZ,NULL,path,&size) ||
        size<4*sizeof(WCHAR) || path[1]!=':' || path[2]!='\\') return FALSE;
    HMODULE module=LoadLibraryExW(path,NULL,LOAD_LIBRARY_AS_DATAFILE);
    if (!module) return FALSE;
    HRSRC res=FindResourceW(module,L"AMAP",L"AMAP");
    size=res ? SizeofResource(module,res) : 0;
    const BYTE *src=size>=32 && size<=4*1024*1024 ? LockResource(LoadResource(module,res)) : NULL;
    BYTE *copy=src ? HeapAlloc(GetProcessHeap(),0,size) : NULL;
    if (copy) {
        for (DWORD i=0;i<size;i++) copy[i]=src[i];
        animation_map=(const DWORD *)copy;
        animation_length=size/sizeof(DWORD);
    }
    FreeLibrary(module);
    return copy!=NULL;
}

HTHEME WINAPI OpenThemeDataForDpi(HWND window,LPCWSTR classes,UINT dpi)
{
    if (!classes) { SetLastError(E_POINTER); return NULL; }
    if (dpi>THEME_MAX_DPI) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    UINT type;
    if (CompareStringOrdinal(classes,-1,L"Animations",-1,TRUE)==CSTR_EQUAL) type=THEME_ANIMATIONS;
    else if (CompareStringOrdinal(classes,-1,L"TimingFunction",-1,TRUE)==CSTR_EQUAL) type=THEME_TIMING;
    else { SetLastError(E_PROP_ID_UNSUPPORTED); return NULL; }
    if (!InitOnceExecuteOnce(&animation_once,load_animations,NULL,NULL)) {
        SetLastError(E_PROP_ID_UNSUPPORTED);
        return NULL;
    }
    const UINT slot=dpi*THEME_CLASSES+type;
    AcquireSRWLockExclusive(&animation_lock);
    if (!animation_handles[slot].refs) {
        if (!(++animation_serial<<16)) ++animation_serial;
        animation_handles[slot].handle=(HTHEME)((animation_serial<<16)|slot);
    }
    HTHEME result=animation_handles[slot].handle;
    animation_handles[slot].refs++;
    ReleaseSRWLockExclusive(&animation_lock);
    SetLastError(ERROR_SUCCESS);
    return result;
}

HTHEME WINAPI OpenThemeData(HWND window,LPCWSTR classes)
{
    return OpenThemeDataForDpi(window,classes,0);
}

HRESULT WINAPI CloseThemeData(HTHEME theme)
{
    UINT slot=LOWORD((ULONG_PTR)theme);
    if (!theme || slot>=THEME_SLOTS) return E_HANDLE;
    HRESULT hr=E_HANDLE;
    AcquireSRWLockExclusive(&animation_lock);
    if (animation_handles[slot].handle==theme) {
        if (!--animation_handles[slot].refs) animation_handles[slot].handle=NULL;
        hr=S_OK;
    }
    ReleaseSRWLockExclusive(&animation_lock);
    return hr;
}

static HRESULT check_animation(HTHEME theme,UINT expected,void *out,DWORD size)
{
    if (!theme) return E_INVALIDARG;
    UINT slot=LOWORD((ULONG_PTR)theme);
    AcquireSRWLockShared(&animation_lock);
    BOOL valid=slot<THEME_SLOTS && animation_handles[slot].handle==theme;
    ReleaseSRWLockShared(&animation_lock);
    if (!valid) return E_HANDLE;
    if (!out && size) return E_INVALIDARG;
    if (slot%THEME_CLASSES!=expected) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    return S_OK;
}

/* A style property has eight DWORDs followed by an eight-byte-aligned
 * payload. AMAP contains inline timing functions (20100) and storyboards
 * (20000). The two size fields in a storyboard are offsets in bytes. */
static const DWORD *animation_record(DWORD id,DWORD part,DWORD state,DWORD *bytes)
{
    const DWORD *p=animation_map;
    DWORD left=animation_length;
    while (left>=8) {
        DWORD size=p[7];
        if (size>(left-8)*sizeof(DWORD)) return NULL;
        if (p[0]==id && p[1]==(id==20100 ? 242u : 241u) && p[3]==part && p[4]==state && !p[5]) {
            *bytes=size;
            return p+8;
        }
        DWORD words=8+((size+7)&~7u)/sizeof(DWORD);
        if (words>left) break;
        left-=words;
        p+=words;
    }
    return NULL;
}
static HRESULT copy_animation(const void *src,DWORD needed,void *out,DWORD size,DWORD *written)
{
    if (written) *written=needed;
    if (size<needed) return HRESULT_FROM_WIN32(ERROR_MORE_DATA);
    for (DWORD i=0;i<needed;i++) ((BYTE *)out)[i]=((const BYTE *)src)[i];
    return S_OK;
}

HRESULT WINAPI GetThemeTimingFunction(HTHEME theme,int timing,TA_TIMINGFUNCTION *out,DWORD size,DWORD *written)
{
    HRESULT hr=check_animation(theme,THEME_TIMING,out,size);
    if (FAILED(hr)) return hr;
    DWORD bytes;
    const DWORD *record=animation_record(20100,timing,0,&bytes);
    if (!record) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    if (bytes!=sizeof(TA_CUBIC_BEZIER) || record[0]!=TTFT_CUBIC_BEZIER)
        return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    return copy_animation(record,bytes,out,size,written);
}

static HRESULT storyboard_data(int storyboard,int target,const DWORD **out)
{
    DWORD size;
    const DWORD *data=animation_record(20000,storyboard,target,&size);
    if (!data) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    if (size<40 || data[0]!=size || (data[1]|data[2])%4 || data[1]<16 ||
        data[1]>size-24 || data[2]<data[1]+24 || data[2]>size)
        return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    *out=data;
    return S_OK;
}

HRESULT WINAPI GetThemeAnimationProperty(HTHEME theme,int storyboard,int target,TA_PROPERTY property,
                                         void *out,DWORD size,DWORD *written)
{
    HRESULT hr=check_animation(theme,THEME_ANIMATIONS,out,size);
    if (hr==E_HANDLE || hr==E_INVALIDARG) return hr;
    if (written) *written=0;
    if ((unsigned)property>TAP_ZORDER) return E_INVALIDARG;
    if (written) *written=sizeof(DWORD);
    if (FAILED(hr)) return hr;
    const DWORD *data;
    hr=storyboard_data(storyboard,target,&data);
    if (FAILED(hr)) return hr;
    return copy_animation(data+data[1]/4+property,sizeof(DWORD),out,size,written);
}

HRESULT WINAPI GetThemeAnimationTransform(HTHEME theme,int storyboard,int target,DWORD index,
                                          TA_TRANSFORM *out,DWORD size,DWORD *written)
{
    HRESULT hr=check_animation(theme,THEME_ANIMATIONS,out,size);
    if (FAILED(hr)) return hr;
    const DWORD *data;
    hr=storyboard_data(storyboard,target,&data);
    if (FAILED(hr)) return hr;
    if (index>=data[data[1]/4+TAP_TRANSFORMCOUNT]) return E_INVALIDARG;
    DWORD offset=data[2];
    for (DWORD i=0;offset<=data[0]-sizeof(DWORD);i++) {
        const DWORD *transform=data+offset/4;
        DWORD bytes;
        switch (transform[0]) {
        case TATT_TRANSLATE_2D: case TATT_SCALE_2D: bytes=sizeof(TA_TRANSFORM_2D); break;
        case TATT_OPACITY: bytes=sizeof(TA_TRANSFORM_OPACITY); break;
        case TATT_CLIP: bytes=sizeof(TA_TRANSFORM_CLIP); break;
        case 0x104: bytes=56; break; /* Three-axis transform in newer visual styles. */
        default: return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
        }
        if (bytes>data[0]-offset) break;
        if (i==index) return copy_animation(transform,bytes,out,size,written);
        offset+=(bytes+7)&~7u;
    }
    return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
}
