#pragma once

static void fail(const char *what)
{
    fprintf(stderr, "%s failed (%lu)\n", what, GetLastError());
    exit(1);
}

struct surface {
    int width, height;
    HDC dc;
    HBITMAP dib;
    HGDIOBJ old;
    DWORD *pixels;
};

static struct surface surface(int width, int height)
{
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,
        .biHeight=-height,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    struct surface s={.width=width,.height=height,.dc=CreateCompatibleDC(NULL)};
    s.dib=CreateDIBSection(s.dc,&info,DIB_RGB_COLORS,(void **)&s.pixels,NULL,0);
    if (!s.dib) fail("CreateDIBSection");
    s.old=SelectObject(s.dc,s.dib);
    return s;
}

static void clear(struct surface s,DWORD rgb)
{
    GdiFlush();
    for (int i=0;i<s.width*s.height;i++) s.pixels[i]=rgb;
}

static void save(struct surface s,const char *name)
{
    char path[256];
    GdiFlush();
    snprintf(path,sizeof(path),"%s-%dx%d.bgra",name,s.width,s.height);
    FILE *out=fopen(path,"wb");
    if (!out || fwrite(s.pixels,4,s.width*s.height,out)!=(size_t)s.width*s.height || fclose(out)) fail(path);
}

static void dispose(struct surface s)
{
    SelectObject(s.dc,s.old);
    DeleteObject(s.dib);
    DeleteDC(s.dc);
}

static void logtext(const WCHAR *str)
{
    char bytes[2048];
    if (WideCharToMultiByte(CP_UTF8,0,str,-1,bytes,sizeof(bytes),NULL,NULL)) fputs(bytes,stdout);
}
