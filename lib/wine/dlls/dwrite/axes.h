struct face_selection {
    DWRITE_FONT_WEIGHT weight;
    DWRITE_FONT_STRETCH width;
    DWRITE_FONT_STYLE style;
};

static HRESULT select_axes(struct face_selection *selection,
        const DWRITE_FONT_AXIS_VALUE *axis_values, UINT32 num_values)
{
    DWRITE_FONT_WEIGHT weight = selection->weight;
    DWRITE_FONT_STRETCH width = selection->width;
    DWRITE_FONT_STYLE style = selection->style;
    if (num_values && !axis_values) return E_INVALIDARG;
    for (UINT32 i = 0; i < num_values; ++i)
    {
        float value = axis_values[i].value;
        if (!isfinite(value)) return E_INVALIDARG;
        switch (axis_values[i].axisTag)
        {
        case DWRITE_FONT_AXIS_TAG_WEIGHT:
            weight = (DWRITE_FONT_WEIGHT)min(999.f, max(1.f, value + .5f));
            break;
        case DWRITE_FONT_AXIS_TAG_WIDTH:
            width = DWRITE_FONT_STRETCH_ULTRA_CONDENSED;
            while (width < DWRITE_FONT_STRETCH_ULTRA_EXPANDED &&
                   value > (opentype_get_width_axis_value(width) +
                            opentype_get_width_axis_value(width + 1)) * .5f) ++width;
            break;
        case DWRITE_FONT_AXIS_TAG_ITALIC:
            if (value >= .5f) style = DWRITE_FONT_STYLE_ITALIC;
            break;
        case DWRITE_FONT_AXIS_TAG_SLANT:
            if (value && style == DWRITE_FONT_STYLE_NORMAL) style = DWRITE_FONT_STYLE_OBLIQUE;
            break;
        default:
            break;
        }
    }
    *selection = (struct face_selection){weight, width, style};
    return S_OK;
}
