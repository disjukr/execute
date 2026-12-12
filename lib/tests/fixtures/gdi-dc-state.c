#include <windows.h>
#include <limits.h>

#define CHECK(test,code) do { if (!(test)) ExitProcess(code); } while (0)

struct dc_state {
    COLORREF ink,paper;
    INT background,rop;
    RECT bounds;
    HBITMAP bitmap;
    HBRUSH brush;
    HPEN pen;
    HRGN clip;
};

static BOOL apply_state(HDC dc,const struct dc_state *state)
{
    return SelectObject(dc,state->bitmap) && SelectObject(dc,state->brush) &&
           SelectObject(dc,state->pen) && SetTextColor(dc,state->ink)!=CLR_INVALID &&
           SetBkColor(dc,state->paper)!=CLR_INVALID && SetBkMode(dc,state->background) &&
           SetROP2(dc,state->rop) && SelectClipRgn(dc,state->clip)==SIMPLEREGION;
}

static BOOL has_state(HDC dc,HRGN scratch,const struct dc_state *state)
{
    RECT clip;
    return GetCurrentObject(dc,OBJ_BITMAP)==state->bitmap &&
           GetCurrentObject(dc,OBJ_BRUSH)==state->brush &&
           GetCurrentObject(dc,OBJ_PEN)==state->pen &&
           GetTextColor(dc)==state->ink && GetBkColor(dc)==state->paper &&
           GetBkMode(dc)==state->background && GetROP2(dc)==state->rop &&
           GetClipRgn(dc,scratch)==(state->clip ? 1 : 0) &&
           GetClipBox(dc,&clip)==SIMPLEREGION &&
           clip.left==state->bounds.left && clip.top==state->bounds.top &&
           clip.right==state->bounds.right && clip.bottom==state->bounds.bottom;
}

void start(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    HRGN scratch=CreateRectRgn(0,0,0,0);
    CHECK(dc && scratch,10);
    static const BITMAPINFO format={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),
        .biWidth=16,.biHeight=-16,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    static struct dc_state states[]={
        {RGB(1,2,3),RGB(30,40,50),OPAQUE,R2_COPYPEN,{0,0,16,16}},
        {RGB(6,5,4),RGB(70,80,90),TRANSPARENT,R2_XORPEN,{1,2,11,12}},
        {RGB(16,15,14),RGB(17,18,19),OPAQUE,R2_NOTCOPYPEN,{3,4,13,14}},
    };
    for (UINT i=0;i<ARRAYSIZE(states);++i) {
        struct dc_state *state=&states[i];
        void *bits=NULL;
        state->bitmap=CreateDIBSection(dc,&format,DIB_RGB_COLORS,&bits,NULL,0);
        state->brush=CreateSolidBrush(state->ink);
        state->pen=CreatePen(PS_SOLID,1,state->paper);
        if (i) state->clip=CreateRectRgn(state->bounds.left,state->bounds.top,
                                        state->bounds.right,state->bounds.bottom);
        CHECK(state->bitmap && bits && state->brush && state->pen && (!i || state->clip),11);
        CHECK(apply_state(dc,state) && has_state(dc,scratch,state),12);
        CHECK(SaveDC(dc)==i+1,13);
    }

    /* A saved app clip must survive mutation and deletion of its source HRGN. */
    CHECK(SetRectRgn(states[1].clip,5,6,7,8) && DeleteObject(states[1].clip),14);
    HDC peer=CreateCompatibleDC(NULL);
    CHECK(peer && !SelectObject(peer,states[0].bitmap),25);
    CHECK(SelectObject(dc,states[0].bitmap)==states[2].bitmap &&
          GetCurrentObject(dc,OBJ_BITMAP)==states[0].bitmap &&
          SelectObject(dc,states[2].bitmap)==states[0].bitmap,26);
    CHECK(SetTextColor(dc,states[0].ink)==states[2].ink,15);
    CHECK(!RestoreDC(dc,0) && !RestoreDC(dc,4) && !RestoreDC(dc,-4) &&
          !RestoreDC(dc,INT_MIN) && SetTextColor(dc,states[2].ink)==states[0].ink &&
          has_state(dc,scratch,&states[2]),16);
    CHECK(RestoreDC(dc,-2) && has_state(dc,scratch,&states[1]),17);
    CHECK(!RestoreDC(dc,2) && has_state(dc,scratch,&states[1]),18);
    CHECK(RestoreDC(dc,1) && has_state(dc,scratch,&states[0]),19);
    CHECK(SelectObject(peer,states[1].bitmap) && !SelectObject(peer,states[0].bitmap) &&
          GetCurrentObject(peer,OBJ_BITMAP)==states[1].bitmap && DeleteDC(peer),27);
    CHECK(!RestoreDC(dc,-1) && SaveDC(dc)==1,20);
    CHECK(apply_state(dc,&states[2]) && RestoreDC(dc,-1) && has_state(dc,scratch,&states[0]),21);

    /* Deleting a DC also releases any remaining saved state. */
    CHECK(SaveDC(dc)==1 && DeleteDC(dc),22);
    for (UINT i=0;i<ARRAYSIZE(states);++i)
        CHECK(DeleteObject(states[i].bitmap) && DeleteObject(states[i].brush) &&
              DeleteObject(states[i].pen),23);
    CHECK(DeleteObject(states[2].clip) && DeleteObject(scratch),24);
    ExitProcess(42);
}
