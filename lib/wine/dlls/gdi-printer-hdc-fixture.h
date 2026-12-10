/* A private printer physical device with spooler-supplied metrics. */
#include "../print/printer-profile.h"

struct printer_device {
    browser_device base;
    struct print_printer_metrics metrics;
    short x_dpi, y_dpi;
    BOOL document;
};
static const struct gdi_dc_funcs printer_driver={.pSelectBrush=select_brush};

static struct printer_device *as_printer_device(DC *dc)
{
    return dc->physDev->funcs==&printer_driver ?
        (struct printer_device *)dc->physDev : NULL;
}

static HDC create_printer_dc(const struct print_printer_profile *profile)
{
    if (!profile) return NULL;
    struct print_printer_provider *provider=calloc(1,sizeof(*provider));
    if (!provider) return NULL;
    struct print_printer_metrics metrics;
    struct print_printer_handle handle;
    if (print_printer_configure(provider,1,profile)) {
        free(provider);
        return NULL;
    }
    size_t length=0;
    while (provider->profile.name[length]) ++length; /* Profile has a validated terminator. */
    if (print_printer_open(provider,provider->profile.name,length,&handle) ||
        print_printer_get_metrics(provider,handle,&metrics) ||
        print_printer_close(provider,handle)) {
        free(provider);
        return NULL;
    }
    const short x_dpi=provider->profile.x_dpi, y_dpi=provider->profile.y_dpi;
    free(provider);

    DC *dc=alloc_dc_ptr(NTGDI_OBJ_DC);
    if (!dc) return NULL;
    struct printer_device *printer=calloc(1,sizeof(*printer));
    if (!printer) { free_dc_ptr(dc); return NULL; }
    printer->base.dev=(struct gdi_physdev){&printer_driver,dc->physDev,dc->hSelf};
    printer->base.dpi_scale=1;
    printer->base.tid=GetCurrentThreadId();
    printer->metrics=metrics;
    printer->x_dpi=x_dpi;
    printer->y_dpi=y_dpi;
    dc->physDev=&printer->base.dev;
    RECT area=metrics.printable_pixels;
    dc->device_rect=dc->attr->vis_rect=(RECT){0,0,area.right-area.left,area.bottom-area.top};
    HDC hdc=dc->hSelf;
    release_dc_ptr(dc);
    return hdc;
}

#ifdef EXECUTE_TEST_GDI_PRINTER_METRICS
HDC WINAPI CreateFixturePrinterDC(const struct print_printer_profile *profile)
{
    return create_printer_dc(profile);
}
#endif

static INT printer_caps(const struct printer_device *printer,INT index)
{
    if (printer->base.tid!=GetCurrentThreadId()) return 0;
    RECT visible=printer->metrics.printable_pixels;
    switch (index) {
    case TECHNOLOGY: return DT_RASPRINTER;
    case HORZRES: return visible.right-visible.left;
    case VERTRES: return visible.bottom-visible.top;
    case PHYSICALWIDTH: return printer->metrics.sheet_pixels.cx;
    case PHYSICALHEIGHT: return printer->metrics.sheet_pixels.cy;
    case PHYSICALOFFSETX: return visible.left;
    case PHYSICALOFFSETY: return visible.top;
    case LOGPIXELSX: return printer->x_dpi;
    case LOGPIXELSY: return printer->y_dpi;
    case BITSPIXEL: return 32; /* Declared raster depth, not a paint capability. */
    case PLANES: return 1;
    default: return 0;
    }
}
