#include <windows.h>
#include <dcomp.h>
#include <winternl.h>

static HWND target_hwnd, upper_hwnd, lower_hwnd;
static HWND child_target_hwnd;
static IDCompositionTarget *child_target;
static IDCompositionDesktopDevice *device;
static IDCompositionVisual2 *root, *upper, *lower;
static IDCompositionTarget *target;
static BOOL green, tint_lower;
static IDCompositionDesktopDevice *producer_device;
static IDCompositionTarget *producer_target, *consumer_target;
static IDCompositionVisual2 *producer_root;
static IDCompositionVisual *consumer_visual;
static void prepare_shared_scene();
static IDCompositionDesktopDevice *blur_device;
static IDCompositionDevice3 *blur_factory;
static IDCompositionTarget *blur_target;
static IDCompositionVisual2 *blur_root;
static IDCompositionGaussianBlurEffect *blur;
static void prepare_blur();
static IDCompositionTarget *clip_target;
static IDCompositionVisual2 *clip_root,*clip_branch,*clip_leaf;
static IDCompositionRectangleClip *clip_object;
static void prepare_clipping();
static IDCompositionTarget *affine_target;
static IDCompositionVisual2 *affine_parent,*affine_child;
static IDCompositionMatrixTransform *affine_object;
static void prepare_affine();
static IDCompositionTranslateTransform *group_translate;
static IDCompositionMatrixTransform *group_scale;
static void prepare_transform_group();
static HWND opacity_upper_hwnd;
static IDCompositionTarget *opacity_target;
static IDCompositionVisual2 *opacity_root,*opacity_branch,*opacity_upper_visual;
static BOOL sampling_pattern;
static IDCompositionRectangleClip *rounded_clip;
static void prepare_rounded_clip();
static IDCompositionEffectGroup *opacity_effect;
static void prepare_opacity();

// MinGW's dcomp.h ends at VisualDebug. Spell the Visual3 overloads in
// Windows ABI order, independently of the compiler's C++ overload order.
struct Visual3 : IDCompositionVisualDebug {
    virtual HRESULT WINAPI SetDepthMode(UINT)=0;
    virtual HRESULT WINAPI AnimateZ(IDCompositionAnimation *)=0;
    virtual HRESULT WINAPI SetOffsetZ(float)=0;
    virtual HRESULT WINAPI AnimateOpacity(IDCompositionAnimation *)=0;
    virtual HRESULT WINAPI SetOpacity(float)=0;
    virtual HRESULT WINAPI TransformObject(IDCompositionTransform3D *)=0;
    virtual HRESULT WINAPI TransformMatrix(const D2D_MATRIX_4X4_F &)=0;
    virtual HRESULT WINAPI SetVisible(BOOL)=0;
};
static const IID visual3_iid={0x2775f462,0xb6c1,0x4015,{0xb0,0xbe,0xb3,0xe7,0xd6,0xa4,0x97,0x6d}};
static Visual3 *opacity_visual;

static void require(bool check, unsigned error) { if (!check) ExitProcess(error); }
extern "C" __declspec(dllimport) int _cputs(const char *);

static LRESULT CALLBACK procedure(HWND hwnd,UINT message,WPARAM w,LPARAM l)
{
    if (message==WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(hwnd,&ps);
        COLORREF color=hwnd==opacity_upper_hwnd ? RGB(255,0,0) : hwnd==upper_hwnd ? (green ? RGB(0,255,0) : RGB(255,0,0))
                     : hwnd==lower_hwnd ? (tint_lower ? RGB(0,255,255) : RGB(255,255,0)) : RGB(0,0,255);
        HBRUSH brush=CreateSolidBrush(color);
        FillRect(dc,&ps.rcPaint,brush);
        DeleteObject(brush);
        if (hwnd==opacity_upper_hwnd && sampling_pattern && ps.rcPaint.right>4) {
            RECT green_rect=ps.rcPaint;
            if (green_rect.left<4) green_rect.left=4;
            HBRUSH pattern=CreateSolidBrush(RGB(0,255,0));
            FillRect(dc,&green_rect,pattern);
            DeleteObject(pattern);
        }
        EndPaint(hwnd,&ps);
        return 0;
    }
    if (message==WM_KEYDOWN && hwnd==target_hwnd) {
        switch (w) {
        case 'A':
            if (child_target_hwnd) {
                require(DestroyWindow(child_target_hwnd),218);
                child_target_hwnd=nullptr;
                require(child_target->Release()==0,219);
                child_target=nullptr;
            }
            if (group_translate) {
                const union {UINT32 bits;float value;} nan={0x7fc00000};
                require(SUCCEEDED(group_translate->SetOffsetX(6.0f)) &&
                    group_translate->SetOffsetX(nan.value)==E_INVALIDARG,150);
                _cputs("group-mutation-staged\n");
                return 0;
            }
            require(SUCCEEDED(upper->SetOffsetX(7)),10);
            require(SUCCEEDED(root->SetOffsetY(9)),11);
            require(SUCCEEDED(root->AddVisual(lower,TRUE,nullptr)),12);
            require(SUCCEEDED(root->AddVisual(upper,TRUE,lower)),13);
            require(FAILED(upper->AddVisual(root,TRUE,nullptr)),14);
            require(FAILED(target->SetRoot(upper)),15);
            require(SUCCEEDED(target->SetRoot(root)),16);
            _cputs("staged\n");
            return 0;
        case 'B':
            if (group_translate) {
                require(SUCCEEDED(device->Commit()),151);
                _cputs("group-mutation-committed\n");
                return 0;
            }
            require(SUCCEEDED(device->Commit()),17);
            _cputs("committed\n");
            return 0;
        case 'C':
            if (rounded_clip) {
                require(SUCCEEDED(device->Commit()),199);
                _cputs("soft-rounded-committed\n");
                return 0;
            }
            if (group_translate) {
                IDCompositionTransform *reversed=nullptr;
                IDCompositionTransform *members[]={group_scale,group_translate};
                require(SUCCEEDED(device->CreateTransformGroup(members,2,&reversed)) &&
                    SUCCEEDED(affine_child->SetTransform(reversed)) && reversed->Release()==1,152);
                require(SUCCEEDED(device->Commit()),153);
                _cputs("group-reversed\n");
                return 0;
            }
            green=TRUE;
            InvalidateRect(upper_hwnd,nullptr,FALSE);
            require(SUCCEEDED(upper->SetOffsetX(10)),18);
            require(SUCCEEDED(device->Commit()),19);
            _cputs("repaint\n");
            return 0;
        case 'D':
            if (rounded_clip) {
                require(SUCCEEDED(opacity_upper_visual->SetBorderMode(DCOMPOSITION_BORDER_MODE_HARD)) &&
                    SUCCEEDED(device->Commit()),200);
                _cputs("hard-rounded-child\n");
                return 0;
            }
            if (group_translate) {
                require(affine_target->Release()==0 && affine_parent->Release()==0 &&
                    affine_child->Release()==0,118);
                affine_target=nullptr;
                require(group_translate->Release()==0 && group_scale->Release()==0,155);
                group_translate=nullptr;
                prepare_opacity();
                _cputs("opacity-staged\n");
                return 0;
            }
            DestroyWindow(upper_hwnd);
            _cputs("destroyed\n");
            return 0;
        case 'E': {
            if (rounded_clip) {
                const D2D_MATRIX_3X2_F fraction={1,0,0,1,0.75f,0};
                require(SUCCEEDED(opacity_upper_visual->SetClip(static_cast<IDCompositionClip *>(nullptr))) &&
                    SUCCEEDED(opacity_upper_visual->SetBorderMode(DCOMPOSITION_BORDER_MODE_INHERIT)) &&
                    SUCCEEDED(opacity_upper_visual->SetTransform(fraction)) && SUCCEEDED(device->Commit()),201);
                _cputs("soft-bitmap-fraction\n");
                return 0;
            }
            if (opacity_target) {
                require(SUCCEEDED(device->Commit()),170);
                _cputs("opacity-layer-committed\n");
                return 0;
            }
            require(target->Release()==0,20);
            target=nullptr;
            require(SUCCEEDED(device->CreateTargetForHwnd(target_hwnd,FALSE,&target)),21);
            target->Release();
            _cputs("released\n");
            return 0;
        }
        case 'F':
            if (rounded_clip) {
                require(SUCCEEDED(opacity_root->SetBorderMode(DCOMPOSITION_BORDER_MODE_INHERIT)) &&
                    SUCCEEDED(device->Commit()),202);
                _cputs("hard-bitmap-default\n");
                return 0;
            }
            if (opacity_target) {
                require(SUCCEEDED(opacity_root->SetOpacityMode(DCOMPOSITION_OPACITY_MODE_MULTIPLY)) &&
                    opacity_root->SetOpacityMode(static_cast<DCOMPOSITION_OPACITY_MODE>(27))==E_INVALIDARG,171);
                _cputs("opacity-multiply-staged\n");
                return 0;
            }
            prepare_shared_scene();
            _cputs("share-prepared\n");
            return 0;
        case 'G':
            if (opacity_target) {
                require(SUCCEEDED(device->Commit()),172);
                _cputs("opacity-multiply-committed\n");
                return 0;
            }
            require(SUCCEEDED(device->Commit()),57);
            _cputs("share-consumer-committed\n");
            return 0;
        case 'H':
            if (opacity_target) {
                require(SUCCEEDED(opacity_branch->SetOpacityMode(DCOMPOSITION_OPACITY_MODE_LAYER)) &&
                    SUCCEEDED(device->Commit()),173);
                _cputs("opacity-child-layer\n");
                return 0;
            }
            require(SUCCEEDED(producer_device->Commit()),58);
            _cputs("share-producer-committed\n");
            return 0;
        case '8': {
            if (opacity_target) {
                IDCompositionVisualDebug *debug;
                require(SUCCEEDED(opacity_root->QueryInterface(visual3_iid,(void **)&opacity_visual)) &&
                    SUCCEEDED(opacity_visual->QueryInterface(__uuidof(IDCompositionVisualDebug),(void **)&debug)) &&
                    debug==opacity_visual && SUCCEEDED(opacity_visual->SetOpacity(0.5f)),211);
                debug->Release();
                _cputs("visual-opacity-staged\n");
                return 0;
            }
            const D2D_MATRIX_3X2_F rotate={0,1,-1,0,32,-10};
            require(SUCCEEDED(consumer_visual->SetTransform(rotate)) && SUCCEEDED(device->Commit()),125);
            _cputs("share-consumer-rotated\n");
            return 0;
        }
        case '9':
            if (opacity_target) {
                require(SUCCEEDED(device->Commit()),212);
                _cputs("visual-opacity-committed\n");
                return 0;
            }
            require(SUCCEEDED(consumer_visual->SetTransform(static_cast<IDCompositionTransform *>(nullptr))) &&
                SUCCEEDED(device->Commit()),126);
            _cputs("share-consumer-reset\n");
            return 0;
        case 'V':
            if (opacity_target) {
                require(SUCCEEDED(opacity_visual->SetVisible(FALSE)) && SUCCEEDED(device->Commit()),213);
                _cputs("visual-hidden\n");
                return 0;
            }
            tint_lower=TRUE;
            InvalidateRect(lower_hwnd,nullptr,FALSE);
            _cputs("share-source-invalidated\n");
            return 0;
        case 'I':
            if (opacity_target) {
                require(SUCCEEDED(opacity_branch->SetOpacityMode(DCOMPOSITION_OPACITY_MODE_INHERIT)) &&
                    SUCCEEDED(opacity_effect->SetOpacity(2.0f)) && SUCCEEDED(device->Commit()),174);
                _cputs("opacity-clamped-opaque\n");
                return 0;
            }
            require(SUCCEEDED(producer_root->SetOffsetX(12)),59);
            _cputs("share-producer-staged\n");
            return 0;
        case 'J':
            if (opacity_target) {
                require(SUCCEEDED(opacity_effect->SetOpacity(-1.0f)) && SUCCEEDED(device->Commit()),175);
                _cputs("opacity-clamped-zero\n");
                return 0;
            }
            require(SUCCEEDED(producer_device->Commit()),60);
            _cputs("share-producer-moved\n");
            return 0;
        case 'K':
            if (opacity_target) {
                require(SUCCEEDED(opacity_root->SetEffect(nullptr)) && opacity_effect->Release()==0 &&
                    SUCCEEDED(device->Commit()),176);
                _cputs("opacity-removed\n");
                return 0;
            }
            require(producer_target->Release()==0,61);
            producer_root->Release();
            producer_device->Release();
            _cputs("share-producer-released\n");
            return 0;
        case 'L':
            if (opacity_target) {
                require(SUCCEEDED(opacity_visual->SetVisible(TRUE)) && SUCCEEDED(opacity_visual->SetOpacity(1.0f)) &&
                    SUCCEEDED(device->Commit()),214);
                opacity_visual->Release();
                _cputs("visual-visible\n");
                return 0;
            }
            require(consumer_target->Release()==0 && consumer_visual->Release()==0,62);
            _cputs("share-consumer-released\n");
            return 0;
        case 'M':
            if (opacity_target) {
                sampling_pattern=TRUE;
                InvalidateRect(opacity_upper_hwnd,nullptr,FALSE);
                const D2D_MATRIX_3X2_F scale={3,0,0,1,8,0};
                require(SUCCEEDED(opacity_upper_visual->SetOffsetX(0.0f)) &&
                    SUCCEEDED(opacity_upper_visual->SetTransform(scale)) && SUCCEEDED(device->Commit()),185);
                _cputs("sampling-default-nearest\n");
                return 0;
            }
            prepare_blur();
            _cputs("blur-staged\n");
            return 0;
        case 'N':
            if (opacity_target) {
                require(SUCCEEDED(opacity_root->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR)) &&
                    opacity_root->SetBitmapInterpolationMode(static_cast<DCOMPOSITION_BITMAP_INTERPOLATION_MODE>(27))==
                    E_INVALIDARG,186);
                _cputs("sampling-linear-staged\n");
                return 0;
            }
            require(SUCCEEDED(blur_factory->Commit()),79);
            _cputs("blur-committed\n");
            return 0;
        case 'O':
            if (opacity_target) {
                require(SUCCEEDED(device->Commit()),187);
                _cputs("sampling-linear-committed\n");
                return 0;
            }
            require(SUCCEEDED(blur->SetStandardDeviation(0.0f)),80);
            _cputs("blur-zero-staged\n");
            return 0;
        case 'P':
            if (opacity_target) {
                require(SUCCEEDED(opacity_upper_visual->SetBitmapInterpolationMode(
                    DCOMPOSITION_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR)) && SUCCEEDED(device->Commit()),188);
                _cputs("sampling-child-nearest\n");
                return 0;
            }
            require(SUCCEEDED(blur_factory->Commit()),81);
            _cputs("blur-zero-committed\n");
            return 0;
        case 'R':
            if (opacity_target) {
                require(SUCCEEDED(opacity_upper_visual->SetBitmapInterpolationMode(
                    DCOMPOSITION_BITMAP_INTERPOLATION_MODE_INHERIT)) && SUCCEEDED(device->Commit()),189);
                _cputs("sampling-child-inherit\n");
                return 0;
            }
            require(blur_target->Release()==0 && blur_root->Release()==0 && blur->Release()==0,82);
            blur_device->Release();
            require(blur_factory->Release()==0,83);
            _cputs("blur-released\n");
            return 0;
        case 'S':
            if (opacity_target) {
                require(SUCCEEDED(opacity_root->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_INHERIT)) &&
                    SUCCEEDED(device->Commit()),190);
                _cputs("sampling-nearest-restored\n");
                return 0;
            }
            prepare_clipping();
            _cputs("clip-staged\n");
            return 0;
        case 'T':
            if (opacity_target) {
                prepare_rounded_clip();
                require(SUCCEEDED(device->Commit()),191);
                _cputs("rounded-clip-committed\n");
                return 0;
            }
            require(SUCCEEDED(device->Commit()),95);
            _cputs("clip-committed\n");
            return 0;
        case 'U':
            if (opacity_target) {
                require(SUCCEEDED(rounded_clip->SetTopLeftRadiusX(0.0f)),192);
                _cputs("rounded-corner-staged\n");
                return 0;
            }
            require(SUCCEEDED(clip_object->SetRight(4)),96);
            _cputs("clip-object-staged\n");
            return 0;
        case 'W':
            if (opacity_target) {
                require(SUCCEEDED(device->Commit()),193);
                _cputs("rounded-corner-squared\n");
                return 0;
            }
            require(SUCCEEDED(device->Commit()),97);
            _cputs("clip-object-committed\n");
            return 0;
        case 'X': {
            if (opacity_target) {
                const D2D_MATRIX_3X2_F rotate={0,1,-1,0,32,-5};
                require(SUCCEEDED(rounded_clip->SetTopLeftRadiusX(6.0f)) &&
                    SUCCEEDED(opacity_upper_visual->SetTransform(rotate)) && SUCCEEDED(device->Commit()),194);
                _cputs("rounded-clip-rotated\n");
                return 0;
            }
            const D2D_RECT_F rect={2,1,14,6};
            const union {UINT32 bits;float value;} nan={0x7fc00000};
            const D2D_RECT_F invalid={nan.value,0,19,10};
            require(SUCCEEDED(clip_branch->SetClip(rect)) &&
                clip_branch->SetClip(invalid)==E_INVALIDARG && clip_object->Release()==0,98);
            clip_object=nullptr;
            require(SUCCEEDED(device->Commit()),99);
            _cputs("clip-rectangle-committed\n");
            return 0;
        }
        case 'Y':
            if (opacity_target) {
                require(SUCCEEDED(rounded_clip->SetBottomRightRadiusX(21.0f)) &&
                    device->Commit()==E_NOTIMPL && SUCCEEDED(rounded_clip->SetBottomRightRadiusX(6.0f)),195);
                _cputs("overlapping-radius-rejected\n");
                return 0;
            }
            require(SUCCEEDED(clip_branch->SetClip(static_cast<IDCompositionClip *>(nullptr))) &&
                SUCCEEDED(device->Commit()),100);
            _cputs("clip-removed\n");
            return 0;
        case 'Z': {
            if (rounded_clip) {
                require(SUCCEEDED(opacity_upper_visual->SetTransform(static_cast<IDCompositionTransform *>(nullptr))) &&
                    SUCCEEDED(device->Commit()),203);
                require(SUCCEEDED(opacity_root->SetBorderMode(DCOMPOSITION_BORDER_MODE_SOFT)) &&
                    opacity_root->SetBorderMode(static_cast<DCOMPOSITION_BORDER_MODE>(27))==E_INVALIDARG,204);
                _cputs("soft-rounded-staged\n");
                return 0;
            }
            const D2D_RECT_F empty={3,0,3,10};
            require(SUCCEEDED(clip_leaf->SetClip(empty)) && SUCCEEDED(device->Commit()),101);
            _cputs("clip-empty\n");
            return 0;
        }
        case '1':
            if (!clip_target) {
                require(SUCCEEDED(root->RemoveVisual(upper)) && SUCCEEDED(root->AddVisual(upper,TRUE,nullptr)) &&
                    SUCCEEDED(device->Commit()),220);
                _cputs("insert-bottom\n");
                return 0;
            }
            require(clip_target->Release()==0 && clip_root->Release()==0 &&
                clip_branch->Release()==0 && clip_leaf->Release()==0,102);
            prepare_affine();
            require(SUCCEEDED(device->Commit()),111);
            _cputs("affine-identity\n");
            return 0;
        case '2': {
            if (!affine_object) {
                require(SUCCEEDED(root->RemoveVisual(upper)) && SUCCEEDED(root->AddVisual(upper,FALSE,nullptr)) &&
                    SUCCEEDED(device->Commit()),221);
                _cputs("insert-top\n");
                return 0;
            }
            const union {UINT32 bits;float value;} nan={0x7fc00000};
            require(SUCCEEDED(affine_object->SetMatrixElement(2,0,5.0f)) &&
                affine_object->SetMatrixElement(-1,0,5.0f)==E_INVALIDARG &&
                affine_object->SetMatrixElement(2,2,5.0f)==E_INVALIDARG &&
                affine_object->SetMatrixElement(2,0,nan.value)==E_INVALIDARG,112);
            _cputs("affine-staged\n");
            return 0;
        }
        case '3':
            require(SUCCEEDED(device->Commit()),113);
            _cputs("affine-shifted\n");
            return 0;
        case '4': {
            const D2D_MATRIX_3X2_F rotate={0,1,-1,0,30,0};
            require(SUCCEEDED(affine_parent->SetTransform(rotate)) && SUCCEEDED(device->Commit()),114);
            _cputs("affine-rotated\n");
            return 0;
        }
        case '5': {
            const D2D_MATRIX_3X2_F skew={1,0,1,1,8,0};
            const union {UINT32 bits;float value;} nan={0x7fc00000};
            const D2D_MATRIX_3X2_F invalid={nan.value,0,1,1,8,0};
            require(SUCCEEDED(affine_parent->SetTransform(skew)) &&
                affine_parent->SetTransform(invalid)==E_INVALIDARG && SUCCEEDED(device->Commit()),115);
            _cputs("affine-skewed\n");
            return 0;
        }
        case '6': {
            const D2D_MATRIX_3X2_F degenerate={1,1,1,1,0,0};
            require(SUCCEEDED(affine_parent->SetTransform(degenerate)) && SUCCEEDED(device->Commit()),116);
            _cputs("affine-degenerate\n");
            return 0;
        }
        case '7': {
            const D2D_MATRIX_3X2_F scale={2,0,0,1,0,0};
            require(SUCCEEDED(affine_parent->SetTransform(static_cast<IDCompositionTransform *>(nullptr))) &&
                SUCCEEDED(affine_child->SetTransform(scale)) && affine_object->Release()==0 &&
                SUCCEEDED(device->Commit()),117);
            affine_object=nullptr;
            _cputs("affine-scaled\n");
            return 0;
        }
        case '0':
            prepare_transform_group();
            require(SUCCEEDED(device->Commit()),154);
            _cputs("group-committed\n");
            return 0;
        case 'Q':
            require(opacity_target->Release()==0 && opacity_root->Release()==0 && opacity_branch->Release()==0 &&
                opacity_upper_visual->Release()==0 && rounded_clip->Release()==0,177);
            DestroyWindow(opacity_upper_hwnd);
            lower->Release();
            upper->Release();
            root->Release();
            device->Release();
            ExitProcess(42);
        }
    }
    return DefWindowProcW(hwnd,message,w,l);
}

extern "C" __declspec(dllimport) HRESULT WINAPI DCompositionCreateSharedVisualHandle(HANDLE *);
extern "C" __declspec(dllimport) HRESULT WINAPI DCompositionCreateTargetForHandle(HANDLE, void **);
extern "C" __declspec(dllimport) NTSTATUS NTAPI NtDuplicateObject(HANDLE,HANDLE,HANDLE,HANDLE *,ACCESS_MASK,ULONG,ULONG);

static void check_shared_handle()
{
    HMODULE dll=GetModuleHandleW(L"dcomp.dll");
    require(dll && GetProcAddress(dll,MAKEINTRESOURCEA(1040)) &&
        !GetProcAddress(dll,"DCompositionCreateSharedVisualHandle"),28);
    const char *factory_names[]={"DCompositionCreateDevice","DCompositionCreateDevice2","DCompositionCreateDevice3"};
    for (unsigned i=0;i<3;++i) {
        const auto factory=GetProcAddress(dll,factory_names[i]);
        require(factory && factory==GetProcAddress(dll,MAKEINTRESOURCEA(1020+i)),43);
    }
    require(DCompositionCreateSharedVisualHandle(nullptr)==(HRESULT)0xc000000d,29);
    HANDLE share=nullptr, second=nullptr, duplicate=nullptr;
    require(SUCCEEDED(DCompositionCreateSharedVisualHandle(&share)) && share,30);
    require(SUCCEEDED(DCompositionCreateSharedVisualHandle(&second)) && second && second!=share,31);
    require(NtDuplicateObject((HANDLE)-1,share,(HANDLE)-1,&duplicate,0,0,DUPLICATE_SAME_ACCESS)==0 &&
        duplicate && duplicate!=share && duplicate!=second,32);

    alignas(8) unsigned char bytes[160];
    ULONG returned=0;
    require(NtQueryObject(share,ObjectTypeInformation,bytes,1,&returned)==(NTSTATUS)0xc0000004 &&
        returned>sizeof(PUBLIC_OBJECT_TYPE_INFORMATION) && returned<=sizeof(bytes),33);
    require(NtQueryObject(share,ObjectTypeInformation,bytes,sizeof(bytes),&returned)==0,34);
    const auto *info=reinterpret_cast<PUBLIC_OBJECT_TYPE_INFORMATION *>(bytes);
    const WCHAR name[]=L"Composition";
    require(info->TypeName.Length==sizeof(name)-sizeof(WCHAR) && info->TypeName.MaximumLength==sizeof(name),35);
    for (unsigned i=0;i<sizeof(name)/sizeof(*name);++i) require(info->TypeName.Buffer[i]==name[i],36);

    PUBLIC_OBJECT_BASIC_INFORMATION basic{};
    require(NtQueryObject(share,ObjectBasicInformation,&basic,sizeof(basic),&returned)==0 &&
        basic.GrantedAccess==1 && basic.Attributes==0 && basic.HandleCount==2,37);
    require(CloseHandle(share) && !CloseHandle(share),38);
    require(NtQueryObject(share,ObjectBasicInformation,&basic,sizeof(basic),&returned)==(NTSTATUS)0xc0000008,39);
    require(NtQueryObject(duplicate,ObjectBasicInformation,&basic,sizeof(basic),&returned)==0 &&
        basic.GrantedAccess==1 && basic.HandleCount==1,40);
    require(CloseHandle(duplicate) && CloseHandle(second),41);
    _cputs("shared-visual NT handles verified\n");
}

static void check_shared_target()
{
    HMODULE dll=GetModuleHandleW(L"dcomp.dll");
    require(dll && GetProcAddress(dll,MAKEINTRESOURCEA(1038)) &&
        !GetProcAddress(dll,"DCompositionCreateTargetForHandle"),44);
    IUnknown *target=reinterpret_cast<IUnknown *>(1);
    HANDLE share=nullptr;
    require(DCompositionCreateTargetForHandle(nullptr,reinterpret_cast<void **>(&target))==E_INVALIDARG &&
        target==reinterpret_cast<IUnknown *>(1),45);
    require(SUCCEEDED(DCompositionCreateSharedVisualHandle(&share)) && share,46);
    require(DCompositionCreateTargetForHandle(share,nullptr)==E_INVALIDARG,47);
    require(DCompositionCreateTargetForHandle(share,reinterpret_cast<void **>(&target))==S_OK &&
        target && target!=reinterpret_cast<IUnknown *>(1),48);

    PUBLIC_OBJECT_BASIC_INFORMATION basic{};
    require(NtQueryObject(share,ObjectBasicInformation,&basic,sizeof(basic),nullptr)==0 &&
        basic.HandleCount==2,49);
    IUnknown *identity=nullptr;
    require(SUCCEEDED(target->QueryInterface(__uuidof(IUnknown),reinterpret_cast<void **>(&identity))) &&
        identity==target && identity->Release()==1,50);
    require(target->AddRef()==2 && target->Release()==1,51);
    const IID rejected[]={
        {0xeacdd04c,0x117e,0x4e17,{0x88,0xf4,0xd1,0xb1,0x2b,0x0e,0x3d,0x89}}, /* IDCompositionTarget */
        {0xaf86e2e0,0xb12d,0x4c6a,{0x9c,0x5a,0xd7,0xaa,0x65,0x10,0x1e,0x90}}, /* IInspectable */
        {0xa1bea8ba,0xd726,0x4663,{0x81,0x29,0x6b,0x5e,0x79,0x27,0xff,0xa6}}, /* ICompositionTarget */
    };
    for (const auto &iid : rejected) {
        void *value=reinterpret_cast<void *>(1);
        require(target->QueryInterface(iid,&value)==E_NOINTERFACE && value==nullptr,52);
    }
    require(target->Release()==0 &&
        NtQueryObject(share,ObjectBasicInformation,&basic,sizeof(basic),nullptr)==0 &&
        basic.HandleCount==1,53);

    // The holder owns a separate reference, not the caller's handle slot.
    require(DCompositionCreateTargetForHandle(share,reinterpret_cast<void **>(&target))==S_OK &&
        target && CloseHandle(share),54);
    require(SUCCEEDED(target->QueryInterface(__uuidof(IUnknown),reinterpret_cast<void **>(&identity))) &&
        identity==target && identity->Release()==1 && target->Release()==0,55);
    target=reinterpret_cast<IUnknown *>(1);
    require(DCompositionCreateTargetForHandle(share,reinterpret_cast<void **>(&target))==S_OK &&
        target==nullptr,56);
    _cputs("shared-target COM ownership verified\n");
}

// Exact ABI exercised on native Windows by Wine Staging patches 0024/0026:
// IDCompositionDesktopDevicePartner inherits the desktop vtable, with the
// third additional slot accepting a #1040 handle, a requested IID and out.
static void prepare_shared_scene()
{
    const IID partner_iid={0xd14b6158,0xc3fa,0x4bce,{0x9c,0x1f,0xb6,0x1d,0x86,0x65,0xea,0xb0}};
    const IID target_iid={0xeacdd04c,0x117e,0x4e17,{0x88,0xf4,0xd1,0xb1,0x2b,0x0e,0x3d,0x89}};
    const IID visual_iid={0x4d93059d,0x097b,0x4651,{0x9a,0x60,0xf0,0xf2,0x51,0x16,0xe2,0xf3}};
    const IID visual2_iid={0xe8de1639,0x4331,0x4b26,{0xbc,0x5f,0x6a,0x32,0x1d,0x34,0x7a,0x85}};
    using open_shared=HRESULT (WINAPI *)(IUnknown *,HANDLE,REFIID,void **);
    IUnknown *producer_partner=nullptr,*consumer_partner=nullptr;
    require(SUCCEEDED(DCompositionCreateDevice2(nullptr,__uuidof(IDCompositionDesktopDevice),
        reinterpret_cast<void **>(&producer_device))) && producer_device!=device,63);
    require(SUCCEEDED(producer_device->QueryInterface(partner_iid,reinterpret_cast<void **>(&producer_partner))) &&
        producer_partner==producer_device,64);
    require(SUCCEEDED(device->QueryInterface(partner_iid,reinterpret_cast<void **>(&consumer_partner))) &&
        consumer_partner==device,65);
    const auto produce=reinterpret_cast<open_shared>((*reinterpret_cast<void ***>(producer_partner))[29]);
    const auto consume=reinterpret_cast<open_shared>((*reinterpret_cast<void ***>(consumer_partner))[29]);
    HANDLE share=nullptr;
    require(SUCCEEDED(DCompositionCreateSharedVisualHandle(&share)),66);
    require(SUCCEEDED(produce(producer_partner,share,target_iid,reinterpret_cast<void **>(&producer_target))),67);
    void *missing=reinterpret_cast<void *>(1);
    require(produce(producer_partner,share,visual2_iid,&missing)==E_NOINTERFACE && !missing,68);
    require(SUCCEEDED(consume(consumer_partner,share,visual_iid,reinterpret_cast<void **>(&consumer_visual))),69);
    IUnknown *query=nullptr;
    require(SUCCEEDED(consumer_visual->QueryInterface(visual2_iid,reinterpret_cast<void **>(&query))) &&
       query==consumer_visual,70);
    query->Release();
    require(producer_target->QueryInterface(visual_iid,&missing)==E_NOINTERFACE && !missing,71);
    PUBLIC_OBJECT_BASIC_INFORMATION basic{};
    require(NtQueryObject(share,ObjectBasicInformation,&basic,sizeof(basic),nullptr)==0 &&
        basic.HandleCount==3 && CloseHandle(share),72);
    require(FAILED(consume(consumer_partner,share,visual_iid,&missing)) && !missing,73);
    producer_partner->Release();
    consumer_partner->Release();
    require(SUCCEEDED(producer_device->CreateVisual(&producer_root)),74);
    IUnknown *wnd_content=nullptr;
    require(SUCCEEDED(producer_device->CreateSurfaceFromHwnd(lower_hwnd,&wnd_content)),75);
    require(SUCCEEDED(producer_root->SetContent(wnd_content)),76);
    wnd_content->Release();
    const D2D_RECT_F producer_clip={0,0,22,18};
    require(SUCCEEDED(producer_root->SetOffsetX(2)) && SUCCEEDED(producer_root->SetOffsetY(1)) &&
        SUCCEEDED(producer_root->SetClip(producer_clip)) &&
        SUCCEEDED(producer_target->SetRoot(producer_root)),77);
    require(SUCCEEDED(consumer_visual->SetOffsetX(8)) && SUCCEEDED(consumer_visual->SetOffsetY(5)) &&
        SUCCEEDED(device->CreateTargetForHwnd(target_hwnd,FALSE,&consumer_target)) &&
        SUCCEEDED(consumer_target->SetRoot(consumer_visual)),78);
}
static void prepare_blur()
{
    const auto &desktop=__uuidof(IDCompositionDesktopDevice);
    const auto &device3=__uuidof(IDCompositionDevice3);
    void *out=reinterpret_cast<void *>(1);
    require(DCompositionCreateDevice3(nullptr,device3,&out)==E_NOINTERFACE && !out,84);
    require(DCompositionCreateDevice3(reinterpret_cast<IUnknown *>(1),desktop,&out)==E_NOTIMPL && !out,85);
    IDCompositionDesktopDevice *direct_desktop=nullptr;
    require(DCompositionCreateDevice3(nullptr,desktop,
        reinterpret_cast<void **>(&direct_desktop))==S_OK && direct_desktop,86);
    direct_desktop->Release();

    IDCompositionDevice *legacy=nullptr;
    require(DCompositionCreateDevice3(nullptr,__uuidof(IDCompositionDevice),
        reinterpret_cast<void **>(&legacy))==S_OK && legacy,205);
    require(legacy->QueryInterface(device3,reinterpret_cast<void **>(&blur_factory))==S_OK &&
        blur_factory,87);
    IDCompositionDevice2 *device2=nullptr;
    require(blur_factory->QueryInterface(__uuidof(IDCompositionDevice2),
        reinterpret_cast<void **>(&device2))==S_OK && device2 &&
        device2->QueryInterface(desktop,reinterpret_cast<void **>(&blur_device))==S_OK &&
        blur_device,206);

    const auto &unknown=__uuidof(IUnknown);
    IUnknown *legacy_identity=nullptr,*desktop_identity=nullptr,*v2_identity=nullptr,*v3_identity=nullptr;
    require(legacy->QueryInterface(unknown,reinterpret_cast<void **>(&legacy_identity))==S_OK &&
        blur_device->QueryInterface(unknown,reinterpret_cast<void **>(&desktop_identity))==S_OK &&
        device2->QueryInterface(unknown,reinterpret_cast<void **>(&v2_identity))==S_OK &&
        blur_factory->QueryInterface(unknown,reinterpret_cast<void **>(&v3_identity))==S_OK &&
        legacy_identity && legacy_identity==desktop_identity && legacy_identity==v2_identity &&
        legacy_identity==v3_identity,207);
    legacy_identity->Release();
    desktop_identity->Release();
    v2_identity->Release();
    v3_identity->Release();
    legacy->Release();
    device2->Release(); // The actual blur and Commit use surviving projections only.
    require(SUCCEEDED(blur_factory->CreateGaussianBlurEffect(&blur)),88);
    require(blur_factory->CreateSurface(24,18,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_IGNORE,
        reinterpret_cast<IDCompositionSurface **>(&out))==E_INVALIDARG && !out,89);
    const union {UINT32 bits;float value;} nan={0x7fc00000};
    require(blur->SetStandardDeviation(nan.value)==E_INVALIDARG && blur->SetStandardDeviation(-1.0f)==E_NOTIMPL,90);
    require(blur->SetBorderMode(D2D1_BORDER_MODE_HARD)==E_NOTIMPL &&
        SUCCEEDED(blur->SetBorderMode(D2D1_BORDER_MODE_SOFT)) &&
        SUCCEEDED(blur->SetStandardDeviation(2.0f)),91);
    require(SUCCEEDED(blur_device->CreateTargetForHwnd(target_hwnd,FALSE,&blur_target)) &&
        SUCCEEDED(blur_factory->CreateVisual(&blur_root)) &&
        SUCCEEDED(blur_root->SetEffect(blur)) &&
        SUCCEEDED(blur_target->SetRoot(blur_root)),92);
    IUnknown *content=nullptr;
    require(SUCCEEDED(blur_device->CreateSurfaceFromHwnd(lower_hwnd,&content)),93);
    const float positions[]={-24,8,32};
    for (auto x : positions) {
        IDCompositionVisual2 *leaf=nullptr;
        require(SUCCEEDED(blur_factory->CreateVisual(&leaf)) &&
            SUCCEEDED(leaf->SetContent(content)) && SUCCEEDED(leaf->SetOffsetX(x)) &&
            SUCCEEDED(leaf->SetOffsetY(-3.0f)) && SUCCEEDED(blur_root->AddVisual(leaf,TRUE,nullptr)),94);
        leaf->Release();
    }
    content->Release();
}

static void prepare_clipping()
{
    require(SUCCEEDED(device->CreateTargetForHwnd(target_hwnd,FALSE,&clip_target)) &&
        SUCCEEDED(device->CreateVisual(&clip_root)) && SUCCEEDED(device->CreateVisual(&clip_branch)) &&
        SUCCEEDED(device->CreateVisual(&clip_leaf)) && SUCCEEDED(device->CreateRectangleClip(&clip_object)),103);
    const IID base_clip={0x64ac3703,0x9d3f,0x45ec,{0xa1,0x09,0x7c,0xac,0x0e,0x7a,0x13,0xa7}};
    IUnknown *identity=nullptr;
    require(SUCCEEDED(clip_object->QueryInterface(base_clip,reinterpret_cast<void **>(&identity))) &&
        identity==clip_object && identity->Release()==1,104);
    const union {UINT32 bits;float value;} nan={0x7fc00000};
    require(SUCCEEDED(clip_object->SetLeft(2)) && SUCCEEDED(clip_object->SetTop(1)) &&
        SUCCEEDED(clip_object->SetRight(10)) && SUCCEEDED(clip_object->SetBottom(6)) &&
        clip_object->SetBottom(nan.value)==E_INVALIDARG,105);
    IDCompositionDesktopDevice *different_device=nullptr;
    IDCompositionRectangleClip *foreign_clip=nullptr;
    require(SUCCEEDED(DCompositionCreateDevice2(nullptr,__uuidof(IDCompositionDesktopDevice),
        reinterpret_cast<void **>(&different_device))) &&
        SUCCEEDED(different_device->CreateRectangleClip(&foreign_clip)) &&
        clip_branch->SetClip(foreign_clip)==E_INVALIDARG,106);
    require(foreign_clip->Release()==0 && different_device->Release()==0,107);
    IUnknown *content=nullptr;
    IDCompositionVisual2 *sibling=nullptr;
    const D2D_RECT_F leaf_rect={3,0,13,10};
    require(SUCCEEDED(device->CreateSurfaceFromHwnd(lower_hwnd,&content)) &&
        SUCCEEDED(clip_leaf->SetContent(content)) && SUCCEEDED(clip_leaf->SetOffsetX(1.0f)) &&
        SUCCEEDED(clip_leaf->SetOffsetY(1.0f)) && SUCCEEDED(clip_leaf->SetClip(leaf_rect)),108);
    require(SUCCEEDED(clip_branch->SetOffsetX(5.0f)) && SUCCEEDED(clip_branch->SetOffsetY(2.0f)) &&
        SUCCEEDED(clip_branch->SetClip(clip_object)) &&
        SUCCEEDED(clip_branch->AddVisual(clip_leaf,TRUE,nullptr)),109);
    require(SUCCEEDED(device->CreateVisual(&sibling)) &&
        SUCCEEDED(sibling->SetContent(content)) &&
        SUCCEEDED(sibling->SetOffsetX(22.0f)) &&
        SUCCEEDED(clip_root->AddVisual(clip_branch,TRUE,nullptr)) &&
        SUCCEEDED(clip_root->AddVisual(sibling,TRUE,nullptr)) &&
        SUCCEEDED(clip_target->SetRoot(clip_root)),110);
    sibling->Release();
    content->Release();
}

static void prepare_affine()
{
    require(SUCCEEDED(device->CreateTargetForHwnd(target_hwnd,FALSE,&affine_target)) &&
        SUCCEEDED(device->CreateVisual(&affine_parent)) && SUCCEEDED(device->CreateVisual(&affine_child)) &&
        SUCCEEDED(device->CreateMatrixTransform(&affine_object)),119);
    const IID base_transform={0xfd55faa7,0x37e0,0x4c20,{0x95,0xd2,0x9b,0xe4,0x5b,0xc3,0x3f,0x55}};
    IUnknown *identity=nullptr;
    require(SUCCEEDED(affine_object->QueryInterface(base_transform,reinterpret_cast<void **>(&identity))) &&
        identity==affine_object && identity->Release()==1,120);
    IDCompositionDesktopDevice *different_device=nullptr;
    IDCompositionMatrixTransform *foreign=nullptr;
    require(SUCCEEDED(DCompositionCreateDevice2(nullptr,__uuidof(IDCompositionDesktopDevice),
        reinterpret_cast<void **>(&different_device))) && SUCCEEDED(different_device->CreateMatrixTransform(&foreign)) &&
        affine_child->SetTransform(foreign)==E_INVALIDARG,121);
    require(foreign->Release()==0 && different_device->Release()==0,122);
    IUnknown *content=nullptr;
    const D2D_MATRIX_3X2_F identity_matrix={1,0,0,1,0,0};
    const D2D_RECT_F local_clip={0,0,8,6};
    require(SUCCEEDED(device->CreateSurfaceFromHwnd(lower_hwnd,&content)) &&
        SUCCEEDED(affine_child->SetContent(content)) && SUCCEEDED(affine_child->SetClip(local_clip)) &&
        SUCCEEDED(affine_child->SetOffsetX(2.0f)) && SUCCEEDED(affine_child->SetOffsetY(3.0f)) &&
        SUCCEEDED(affine_child->SetTransform(identity_matrix)) &&
        SUCCEEDED(affine_child->SetTransform(affine_object)) && SUCCEEDED(affine_object->SetMatrix(identity_matrix)),123);
    require(SUCCEEDED(affine_parent->SetOffsetX(5.0f)) && SUCCEEDED(affine_parent->SetOffsetY(2.0f)) &&
        SUCCEEDED(affine_parent->AddVisual(affine_child,TRUE,nullptr)) &&
        SUCCEEDED(affine_target->SetRoot(affine_parent)),124);
    content->Release();
}

static void prepare_transform_group()
{
    IDCompositionDevice *legacy=nullptr;
    require(SUCCEEDED(device->QueryInterface(__uuidof(IDCompositionDevice),reinterpret_cast<void **>(&legacy))),156);
    require(SUCCEEDED(legacy->CreateTranslateTransform(&group_translate)) &&
        SUCCEEDED(device->CreateMatrixTransform(&group_scale)),157);
    const D2D_MATRIX_3X2_F scale={2,0,0,1,0,0};
    require(SUCCEEDED(group_translate->SetOffsetX(3.0f)) && SUCCEEDED(group_translate->SetOffsetY(1.0f)) &&
        SUCCEEDED(group_scale->SetMatrix(scale)),158);
    IDCompositionTransform *group=nullptr;
    IDCompositionTransform *members[]={group_translate,group_scale};
    require(SUCCEEDED(legacy->CreateTransformGroup(members,2,&group)),159);
    const IID matrix_iid={0x16cdff07,0xc503,0x419c,{0x83,0xf2,0x09,0x65,0xc7,0xaf,0x1f,0xa6}};
    void *wrong=reinterpret_cast<void *>(1);
    require(group->QueryInterface(matrix_iid,&wrong)==E_NOINTERFACE && !wrong,160);
    const IID base_transform={0xfd55faa7,0x37e0,0x4c20,{0x95,0xd2,0x9b,0xe4,0x5b,0xc3,0x3f,0x55}};
    IUnknown *identity=nullptr;
    require(SUCCEEDED(group->QueryInterface(base_transform,reinterpret_cast<void **>(&identity))) &&
        identity==group && identity->Release()==1,161);
    IDCompositionTransform *invalid=reinterpret_cast<IDCompositionTransform *>(1);
    require(device->CreateTransformGroup(nullptr,2,&invalid)==E_INVALIDARG && !invalid,162);
    members[0]=nullptr;
    require(device->CreateTransformGroup(members,2,&invalid)==E_INVALIDARG && !invalid,163);
    IDCompositionDesktopDevice *foreign=nullptr;
    IDCompositionMatrixTransform *foreign_transform=nullptr;
    require(SUCCEEDED(DCompositionCreateDevice2(nullptr,__uuidof(IDCompositionDesktopDevice),
       reinterpret_cast<void **>(&foreign))) && SUCCEEDED(foreign->CreateMatrixTransform(&foreign_transform)),164);
    members[0]=foreign_transform;
    require(device->CreateTransformGroup(members,2,&invalid)==E_INVALIDARG && !invalid &&
        foreign_transform->Release()==0 && foreign->Release()==0,165);
    IDCompositionTransform *nested=nullptr;
    members[0]=group;
    members[1]=group_translate;
    require(SUCCEEDED(device->CreateTransformGroup(members,2,&nested)) &&
        SUCCEEDED(affine_child->SetTransform(nested)) && nested->Release()==1,166);
    require(group->Release()==1,167);
    legacy->Release();
}

static void prepare_opacity()
{
    const auto &desktop=__uuidof(IDCompositionDesktopDevice);
    opacity_upper_hwnd=CreateWindowExW(WS_EX_LAYERED,L"DComp fixture",L"Opacity source",WS_VISIBLE|WS_POPUP,
        120,44,24,18,nullptr,nullptr,nullptr,nullptr);
    require(opacity_upper_hwnd && SUCCEEDED(device->CreateTargetForHwnd(target_hwnd,FALSE,&opacity_target)) &&
        SUCCEEDED(device->CreateVisual(&opacity_root)) && SUCCEEDED(device->CreateVisual(&opacity_branch)),178);
    IDCompositionDevice *legacy=nullptr;
    require(SUCCEEDED(device->QueryInterface(__uuidof(IDCompositionDevice),reinterpret_cast<void **>(&legacy))) &&
        SUCCEEDED(legacy->CreateEffectGroup(&opacity_effect)),179);
    legacy->Release();
    const IID effect_iid={0xec81b08f,0xbfcb,0x4e8d,{0xb1,0x93,0xa9,0x15,0x58,0x79,0x99,0xe8}};
    IUnknown *identity=nullptr;
    require(SUCCEEDED(opacity_effect->QueryInterface(effect_iid,reinterpret_cast<void **>(&identity))) &&
        identity==opacity_effect && identity->Release()==1,180);
    const union {UINT32 bits;float value;} nan={0x7fc00000};
    require(SUCCEEDED(opacity_effect->SetOpacity(0.5f)) && opacity_effect->SetOpacity(nan.value)==E_INVALIDARG &&
        SUCCEEDED(opacity_effect->SetTransform3D(nullptr)) && SUCCEEDED(opacity_root->SetEffect(opacity_effect)),181);
    IDCompositionDesktopDevice *foreign=nullptr;
    IDCompositionEffectGroup *foreign_effect=nullptr;
    require(SUCCEEDED(DCompositionCreateDevice2(nullptr,desktop,reinterpret_cast<void **>(&foreign))) &&
        SUCCEEDED(foreign->CreateEffectGroup(&foreign_effect)) && opacity_root->SetEffect(foreign_effect)==E_INVALIDARG &&
        foreign_effect->Release()==0 && foreign->Release()==0,182);
    const HWND windows[]={lower_hwnd,opacity_upper_hwnd};
    IDCompositionVisual2 *below=nullptr;
    for (unsigned i=0;i<2;++i) {
        IDCompositionVisual2 *leaf=nullptr;
        IUnknown *image=nullptr;
        require(SUCCEEDED(device->CreateVisual(&leaf)) && SUCCEEDED(device->CreateSurfaceFromHwnd(windows[i],&image)) &&
            SUCCEEDED(leaf->SetContent(image)) && SUCCEEDED(leaf->SetOffsetX(i ? 12.0f : 4.0f)) &&
            SUCCEEDED(leaf->SetOffsetY(3.0f)) && SUCCEEDED(opacity_branch->AddVisual(leaf,TRUE,below)),183);
        below=leaf;
        if (i) opacity_upper_visual=leaf;
        else leaf->Release();
        image->Release();
    }
    require(SUCCEEDED(opacity_root->AddVisual(opacity_branch,TRUE,nullptr)) &&
        SUCCEEDED(opacity_target->SetRoot(opacity_root)),184);
}

static void prepare_rounded_clip()
{
    sampling_pattern=FALSE;
    InvalidateRect(opacity_upper_hwnd,nullptr,FALSE);
    require(SUCCEEDED(device->CreateRectangleClip(&rounded_clip)) &&
        SUCCEEDED(rounded_clip->SetLeft(0.0f)) && SUCCEEDED(rounded_clip->SetTop(0.0f)) &&
        SUCCEEDED(rounded_clip->SetRight(20.0f)) && SUCCEEDED(rounded_clip->SetBottom(14.0f)),196);
    const union {UINT32 bits;float value;} nan={0x7fc00000};
    require(SUCCEEDED(rounded_clip->SetTopLeftRadiusX(6.0f)) &&
        SUCCEEDED(rounded_clip->SetTopLeftRadiusY(5.0f)) &&
        SUCCEEDED(rounded_clip->SetTopRightRadiusX(2.0f)) &&
        SUCCEEDED(rounded_clip->SetTopRightRadiusY(6.0f)) &&
        SUCCEEDED(rounded_clip->SetBottomLeftRadiusX(5.0f)) &&
        SUCCEEDED(rounded_clip->SetBottomLeftRadiusY(2.0f)) &&
        SUCCEEDED(rounded_clip->SetBottomRightRadiusX(6.0f)) &&
        SUCCEEDED(rounded_clip->SetBottomRightRadiusY(4.0f)) &&
        rounded_clip->SetBottomRightRadiusY(nan.value)==E_INVALIDARG,197);
    require(SUCCEEDED(opacity_upper_visual->SetTransform(static_cast<IDCompositionTransform *>(nullptr))) &&
        SUCCEEDED(opacity_upper_visual->SetOffsetX(8.0f)) &&
        SUCCEEDED(opacity_upper_visual->SetClip(rounded_clip)),198);
}

extern "C" void start(void)
{
    check_shared_handle();
    check_shared_target();
    require(SUCCEEDED(DCompositionCreateDevice2(nullptr,__uuidof(IDCompositionDesktopDevice),
        reinterpret_cast<void**>(&device))),1);
    IDCompositionDevice *legacy=nullptr;
    require(SUCCEEDED(device->QueryInterface(__uuidof(IDCompositionDevice),
        reinterpret_cast<void**>(&legacy))),2);
    IUnknown *a=nullptr,*b=nullptr;
    require(SUCCEEDED(device->QueryInterface(__uuidof(IUnknown),reinterpret_cast<void**>(&a))) &&
            SUCCEEDED(legacy->QueryInterface(__uuidof(IUnknown),reinterpret_cast<void**>(&b))) && a==b,3);
    a->Release();
    b->Release();
    legacy->Release();

    IDCompositionSurface *no_surface=reinterpret_cast<IDCompositionSurface*>(1);
    require(device->CreateSurface(16,12,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_IGNORE,
                                   &no_surface)==E_INVALIDARG && !no_surface,4);
    WNDCLASSW wc{};
    wc.lpfnWndProc=procedure;
    wc.lpszClassName=L"DComp fixture";
    require(RegisterClassW(&wc)!=0,5);
    target_hwnd=CreateWindowExW(0,wc.lpszClassName,L"Composition target",WS_VISIBLE|WS_OVERLAPPEDWINDOW,
        10,10,80,100,nullptr,nullptr,nullptr,nullptr);
    upper_hwnd=CreateWindowExW(WS_EX_LAYERED,wc.lpszClassName,L"Composition upper",WS_VISIBLE|WS_POPUP,
        120,10,24,18,nullptr,nullptr,nullptr,nullptr);
    lower_hwnd=CreateWindowExW(WS_EX_LAYERED,wc.lpszClassName,L"Composition lower",WS_VISIBLE|WS_POPUP,
        200,10,24,18,nullptr,nullptr,nullptr,nullptr);
    require(target_hwnd && upper_hwnd && lower_hwnd,6);
    require(SUCCEEDED(device->CreateTargetForHwnd(target_hwnd,FALSE,&target)),7);
    IDCompositionTarget *duplicate=reinterpret_cast<IDCompositionTarget*>(1);
    require(FAILED(device->CreateTargetForHwnd(target_hwnd,FALSE,&duplicate)) && !duplicate,8);
    IUnknown *wrapper=reinterpret_cast<IUnknown*>(1);
    require(FAILED(device->CreateSurfaceFromHwnd(target_hwnd,&wrapper)) && !wrapper,9);
    require(SUCCEEDED(device->CreateVisual(&root)) && SUCCEEDED(device->CreateVisual(&upper)) &&
            SUCCEEDED(device->CreateVisual(&lower)),22);
    require(root->SetBackFaceVisibility(DCOMPOSITION_BACKFACE_VISIBILITY_VISIBLE)==S_OK &&
            root->SetBackFaceVisibility(DCOMPOSITION_BACKFACE_VISIBILITY_INHERIT)==S_OK &&
            root->SetBackFaceVisibility(static_cast<DCOMPOSITION_BACKFACE_VISIBILITY>(27))==E_INVALIDARG,219);
    require(SUCCEEDED(device->CreateSurfaceFromHwnd(upper_hwnd,&wrapper)),23);
    require(SUCCEEDED(upper->SetContent(wrapper)),24);
    wrapper->Release();
    require(SUCCEEDED(device->CreateSurfaceFromHwnd(lower_hwnd,&wrapper)),25);
    require(SUCCEEDED(lower->SetContent(wrapper)),26);
    child_target_hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,wc.lpszClassName,L"Composition child target",
        WS_VISIBLE|WS_CHILD,2,2,8,8,target_hwnd,nullptr,nullptr,nullptr);
    require(child_target_hwnd!=nullptr,211);
    require(SUCCEEDED(device->CreateTargetForHwnd(child_target_hwnd,FALSE,&child_target)),212);
    IDCompositionVisual2 *child_visual=nullptr;
    require(SUCCEEDED(device->CreateVisual(&child_visual)) &&
            SUCCEEDED(child_visual->SetContent(wrapper)) &&
            SUCCEEDED(child_target->SetRoot(child_visual)),213);
    wrapper->Release();
    child_visual->Release();
    wrapper=reinterpret_cast<IUnknown*>(1);
    require(FAILED(device->CreateSurfaceFromHwnd(child_target_hwnd,&wrapper)) && !wrapper,214);
    require(SUCCEEDED(device->Commit()),215);
    MSG msg;
    while (GetMessageW(&msg,nullptr,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(27);
}
