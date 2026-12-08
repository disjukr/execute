/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Only compiled with --with-wine-gdi-catalog-fixture. These test host
 * exports are not PE/syscall entries. No guest can stage or certify faces.
 * Fixed two-face, single generation, initial opt-in provider only. */
enum wine_gdi_catalog_fixture_state {
    CATALOG_UNINSTALLED, CATALOG_LOADING, CATALOG_INVALID, CATALOG_COMMITTED, CATALOG_RETIRED,
};

EXPORT("testWineGdiCatalogState") unsigned wine_gdi_catalog_state(void)
{
    return wine_gdi_memory_owned() ? wine_gdi_memory.catalog_state : CATALOG_UNINSTALLED;
}

EXPORT("testWineGdiCatalogBegin") int wine_gdi_catalog_begin(uint32_t generation)
{
    if (!wine_gdi_memory_owned() || !generation || wine_gdi_memory.catalog_state) return 0;
    wine_gdi_memory.catalog_generation=generation;
    wine_gdi_memory.catalog_state=CATALOG_LOADING;
    return 1;
}

static int wine_gdi_catalog_loading(uint32_t generation)
{
    return wine_gdi_memory_owned() && wine_gdi_memory.catalog_state==CATALOG_LOADING &&
           generation==wine_gdi_memory.catalog_generation;
}

EXPORT("testWineGdiCatalogAllocate") BYTE *wine_gdi_catalog_allocate(uint32_t generation,
        unsigned index,uint32_t size)
{
    /* Two bounded private immutable copies, filled synchronously by the
     * fixture host before any PE instruction is run, not guest VM pointers. */
    if (!wine_gdi_catalog_loading(generation) || index>=2 || wine_gdi_memory.catalog_pending[index] ||
        !size || size>65536) return NULL;
    const size_t mapped=WINE_GDI_ROUND_PAGES(sizeof(struct wine_gdi_font_resource)+size);
    begin_mapping();
    struct wine_gdi_font_resource *res=vm_frames(mapped);
    end_mapping();
    if (!res) return NULL;
    res->mapped=mapped;
    res->byte_size=size;
    wine_gdi_memory.catalog_pending[index]=res;
    return res->bytes;
}

static void wine_gdi_catalog_reject(void)
{
    begin_mapping();
    for (unsigned i=0;i<2;++i) {
        struct wine_gdi_font_resource *res=wine_gdi_memory.catalog_pending[i];
        if (res) vm_release_frames(res,res->mapped);
        wine_gdi_memory.catalog_pending[i]=NULL;
    }
    end_mapping();
    wine_gdi_memory.catalog_state=CATALOG_INVALID;
}

EXPORT("testWineGdiCatalogCommit") int wine_gdi_catalog_commit(uint32_t generation)
{
    if (!wine_gdi_catalog_loading(generation)) return 0;
    struct wine_gdi_font_resource *pending[2]={
        wine_gdi_memory.catalog_pending[0],wine_gdi_memory.catalog_pending[1]};
    size_t used=0;
    for (unsigned i=0;i<2;++i) {
        struct wine_gdi_font_resource *res=pending[i];
        if (!res || !sfnt_read_face((struct sfnt_view){res->bytes,res->byte_size},&res->face))
            goto invalid;
        /* Validate the same supported metrics engine and scope as selection.
         * Browser manifest independently pins exact family/SFNT bytes. */
        LOGFONTW probe={.lfHeight=-32,.lfWeight=res->face.weight,.lfItalic=res->face.italic};
        const BYTE charset=(res->face.charsets&1) ? FONT_CHARSET_ANSI : FONT_CHARSET_HANGUL;
        TEXTMETRICW text;
        UINT scale;
        if (!res->face.family[0] || !res->face.charsets ||
            !sfnt_text_metrics(&res->face,&probe,charset,&text,&scale) || !scale || text.tmHeight<=0)
            goto invalid;
        used+=res->mapped;
    }
    if (wine_gdi_font_name_equal(pending[0]->face.family,pending[1]->face.family) ||
        used>WINE_GDI_FONT_BUDGET-wine_gdi_memory.font_bytes) goto invalid;

    wine_gdi_lock();
    for (unsigned i=0;i<2;++i) {
        struct wine_gdi_font_resource *res=pending[i];
        res->token=0; /* Deliberately no public RemoveFontMemResourceEx token. */
        res->fixture_catalog=1;
        res->refs=1;
        res->next=wine_gdi_memory.fonts;
        wine_gdi_memory.fonts=res;
        wine_gdi_memory.catalog_pending[i]=NULL;
    }
    wine_gdi_memory.font_bytes+=used;
    wine_gdi_memory.catalog_state=CATALOG_COMMITTED;
    wine_gdi_unlock();
    return 1;
invalid:
    wine_gdi_catalog_reject();
    return 0;
}

EXPORT("testWineGdiCatalogRetire") int wine_gdi_catalog_retire(uint32_t generation)
{
    if (!wine_gdi_memory_owned() || wine_gdi_memory.catalog_state!=CATALOG_COMMITTED ||
        generation!=wine_gdi_memory.catalog_generation) return 0;

    wine_gdi_lock();
    for (struct wine_gdi_font_resource *res=wine_gdi_memory.fonts;res;res=res->next) {
        if (!res->fixture_catalog) continue;
        res->fixture_catalog=0;
        --res->refs;
    }
    wine_gdi_memory.catalog_state=CATALOG_RETIRED;
    wine_gdi_unlock();
    wine_gdi_reap_fonts();
    return 1;
}
