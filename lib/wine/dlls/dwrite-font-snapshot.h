/* Immutable metadata copied from the guest's enumerable TrueType files. */
struct dwrite_font_snapshot {
    WCHAR family[128];
    WCHAR style[64];
    LANGID family_language,style_language;
    UINT16 glyph_count,weight,stretch;
    BOOL italic;
};
