/* Immutable metadata copied from the guest's enumerable TrueType files. */
struct dwrite_font_snapshot {
    WCHAR family[128];
    WCHAR style[64];
    unsigned short family_language,style_language;
    unsigned short glyph_count,weight,stretch;
    BOOL italic;
};

struct registered_font_resource;
struct dwrite_font_entry {
    struct dwrite_font_snapshot metadata;
    struct registered_font_resource *face;
};
