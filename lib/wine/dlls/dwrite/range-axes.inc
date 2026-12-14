/* Immutable lists are shared by Wine's split ranges. The layout owns the
 * original weight/stretch/style so clearing an override restores them. */
struct range_axes {
    LONG refs;
    UINT32 count;
    DWRITE_FONT_AXIS_VALUE values[];
};

static struct range_axes *copy_axes(const DWRITE_FONT_AXIS_VALUE *values, UINT32 count)
{
    struct range_axes *a = malloc(sizeof(*a) + count * sizeof(*values));
    if (a)
    {
        a->refs = 1;
        a->count = count;
        memcpy(a->values, values, count * sizeof(*values));
    }
    return a;
}

static void release_axes(struct range_axes *a)
{
    if (a && !InterlockedDecrement(&a->refs)) free(a);
}

static BOOL equal_axes(const struct range_axes *a, const struct range_axes *b)
{
    return a == b || (a && b && a->count == b->count &&
            !memcmp(a->values, b->values, a->count * sizeof(*a->values)));
}
