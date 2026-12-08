/* Test-linked copy of the production compact GDI raster/selection plane.
 * No production target includes this file or exports these entry points. */
#include "../../../wine/dlls/gdi32.c"

enum { fixture_catalog_flag=0x80000000u, fixture_magic=0x31434645u };
static ULONGLONG active_generation;
static const WCHAR record_path[]=L"C:\\FontJob\\FixtureLease";

static void release_list(struct registered_font_resource *font)
{
    while (font) {
        struct registered_font_resource *next=font->next;
        release_gdi_face(font);
        font=next;
    }
}

static BOOL read_exact(HANDLE file,void *out,DWORD size)
{
    BYTE *p=out;
    while (size) {
        DWORD copied=0;
        if (!ReadFile(file,p,size,&copied,NULL) || !copied || copied>size) return FALSE;
        p+=copied;
        size-=copied;
    }
    return TRUE;
}

static INT hydrate_font_catalog(void)
{
    HANDLE lease=CreateFileW(record_path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (lease==INVALID_HANDLE_VALUE) return 0;
    struct {DWORD magic,count;ULONGLONG generation;} header;
    struct registered_font_resource *head=NULL,*tail=NULL;
    BOOL staged=FALSE,closed,success=FALSE;
    /* The isolated binary fixture is LE and deliberately small. These
     * bounds and virtual file are not a production provider policy. */
    if (!read_exact(lease,&header,sizeof(header)) || header.magic!=fixture_magic ||
        !header.generation || !header.count || header.count>8) goto done;
    pthread_mutex_lock(&gdi_lock);
    ULONGLONG old_generation=active_generation;
    pthread_mutex_unlock(&gdi_lock);
    if (old_generation) {
        BOOL closed=CloseHandle(lease);
        return closed && old_generation==header.generation;
    }

    for (DWORD i=0;i<header.count;i++) {
        DWORD size;
        if (!read_exact(lease,&size,sizeof(size)) || !size || size>65536) goto done;
        struct registered_font_resource *font=malloc(sizeof(*font)+(SIZE_T)size);
        if (!font) goto done;
        if (!read_exact(lease,font->bytes,size) ||
            !sfnt_read_face((struct sfnt_view){font->bytes,size},&font->face)) {
            free(font);
            goto done;
        }
        font->path=malloc(sizeof(record_path));
        if (!font->path) {free(font);goto done;}
        region_memcpy(font->path,record_path,sizeof(record_path));
        font->path_length=ARRAYSIZE(record_path)-1;
        /* Production needs a first-class provider origin. The fixture's
         * Dll-only high flag isolates these rows from public guest removal
         * (which accepts only FR_PRIVATE/FR_NOT_ENUM), but leaves them enumerable. */
        font->flags=fixture_catalog_flag|FR_PRIVATE;
        font->token=NULL;
        font->references=1;
        font->next=NULL;
        if (tail) tail->next=font;
        else head=font;
        tail=font;
    }
    BYTE trailing;
    DWORD extra;
    staged=ReadFile(lease,&trailing,1,&extra,NULL) && !extra;

done:
    closed=CloseHandle(lease);
    if (closed && staged) {
        pthread_mutex_lock(&gdi_lock);
        if (!active_generation) {
            /* The complete parsed list is published atomically. Put it
             * behind prior app-private registrations to preserve their precedence. */
            struct registered_font_resource **end=&registered_fonts;
            while (*end) end=&(*end)->next;
            *end=head;
            head=NULL;
            active_generation=header.generation;
        }
        success=active_generation==header.generation;
        pthread_mutex_unlock(&gdi_lock);
    }
    release_list(head);
    return success;
}

#ifdef FONT_SESSION_ATTACH
/* The test variant's real PE DLL entrypoint, not an export. Optional
 * catalog failure leaves the DLL usable and publishes no session fonts. */
BOOL WINAPI FontAttach(HINSTANCE module,DWORD reason,LPVOID reserved)
{
    if (reason==DLL_PROCESS_ATTACH) (void)hydrate_font_catalog();
    return TRUE;
}
#else
INT WINAPI FixtureHydrateFontCatalog(void)
{
    return hydrate_font_catalog();
}

/* Test-only process lifetime oracle. Detach under lock; selected faces still
 * hold legitimate compact GDI references until deselection/DC teardown. */
UINT WINAPI FixtureDropFontCatalog(void)
{
    pthread_mutex_lock(&gdi_lock);
    struct registered_font_resource **link=&registered_fonts,*removed=NULL;
    UINT count=0;
    while (*link) {
        struct registered_font_resource *font=*link;
        if (!(font->flags&fixture_catalog_flag)) {link=&font->next;continue;}
        *link=font->next;
        font->next=removed;
        removed=font;
        count++;
    }
    active_generation=0;
    pthread_mutex_unlock(&gdi_lock);
    release_list(removed);
    return count;
}

#endif
